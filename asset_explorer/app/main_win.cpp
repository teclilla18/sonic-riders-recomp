// Asset Explorer: the window around the engine in ../core. One page: pick the disc image, pick a folder, press the button.
// Win32 + Direct3D 11 + Dear ImGui, linked statically (tools/build_asset_explorer.py). Nothing is uploaded, nothing is
// installed, no settings are kept, and the disc image is only ever read.
//
// For tests: AE_IMAGE / AE_FOLDER fill in the two fields, AE_START=1 presses the button, AE_CANCEL=<s> presses Stop after
// that many seconds, AE_ONLY=<keys> ticks only these, AE_SHOT=<file.png> saves the window's picture when AE_SHOT_AT=<s>
// is reached (without it: when the work is done), then closes it; exit code 1 = it did not finish. AE_GAME fills in the optional folder. AE_HIDDEN=1 keeps the window off the screen.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

#include "../core/extract.h"
#include "../core/formats.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "../../runtime/src/third_party/stb_image.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);
using namespace ex;

namespace {
HWND g_wnd;
ID3D11Device* g_dev;
ID3D11DeviceContext* g_ctx;
IDXGISwapChain* g_swap;
ID3D11RenderTargetView* g_rtv;
ID3D11ShaderResourceView* g_logo;
float g_scale = 1;
ImFont *g_font, *g_bold;
bool g_new_scale;

enum Page { kSetup, kRunning, kDone } g_page = kSetup;
fs::path g_image, g_folder, g_extras, g_game;  // g_extras: "Riders Rebuilt content" beside the program
bool g_game_wrong;
DiscCheck g_check{false, ""};
std::atomic<bool> g_checking{false}, g_over{false};
std::thread g_checker, g_worker;
DiscCheck g_new_check;
bool g_on[kCategories];
Progress g_progress;
Result g_result;
std::chrono::steady_clock::time_point g_start;
bool g_ask_close, g_quit;

const ImVec4 kText(0.93f, 0.95f, 0.99f, 1), kDim(0.66f, 0.72f, 0.83f, 1), kGood(0.50f, 0.90f, 0.58f, 1), kBad(1.0f, 0.55f, 0.48f, 1), kYellow(1.0f, 0.85f, 0.10f, 1);

std::string utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring env(const wchar_t* name) {
    wchar_t b[2048];
    DWORD n = GetEnvironmentVariableW(name, b, 2048);
    return n && n < 2048 ? std::wstring(b, n) : std::wstring();
}
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count(); }

void pick_image(const fs::path& p) {
    if (g_checking || p.empty()) return;
    if (g_checker.joinable()) g_checker.join();
    g_image = p;
    g_checking = true;
    g_checker = std::thread([p] { g_new_check = check_disc(p); g_checking = false; PostMessageW(g_wnd, WM_NULL, 0, 0); });
}

fs::path dialog(bool folder, const wchar_t* title = L"Where should the files go?") {
    IFileOpenDialog* d = nullptr;
    fs::path out;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return out;
    DWORD o = 0;
    d->GetOptions(&o);
    if (folder) { d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM); d->SetTitle(title); }
    else {
        static const COMDLG_FILTERSPEC f[]{{L"Disc images (.iso, .gcm, .rvz, .wia)", L"*.iso;*.gcm;*.rvz;*.wia"}, {L"All files", L"*.*"}};
        d->SetOptions(o | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        d->SetFileTypes(2, f);
        d->SetTitle(L"Pick your Sonic Riders disc image");
    }
    IShellItem* i = nullptr;
    if (SUCCEEDED(d->Show(g_wnd)) && SUCCEEDED(d->GetResult(&i))) {
        PWSTR s = nullptr;
        if (SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &s))) { out = s; CoTaskMemFree(s); }
        i->Release();
    }
    d->Release();
    return out;
}

bool usable(int i) { return i != kExtras || !g_extras.empty() || !g_game.empty(); }
unsigned chosen() { unsigned c = 0; for (int i = 0; i < kCategories; ++i) if (usable(i)) c |= unsigned(g_on[i]) << i; return c; }
uint64_t needed() { uint64_t n = 0; for (int i = 0; i < kCategories; ++i) if (g_on[i]) n += uint64_t(kCategoryInfo[i].megabytes) << 20; return n; }

void start() {
    if (g_worker.joinable()) g_worker.join();
    g_progress.cancel = false; g_progress.done = 0; g_progress.total = 1; g_progress.items = 0; g_progress.all_items = 0;
    g_over = false;
    g_page = kRunning;
    g_start = std::chrono::steady_clock::now();
    Options o;
    o.image = g_image; o.folder = g_folder; o.categories = chosen(); o.extras = g_extras; o.game_folder = g_game;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);  // don't fall asleep half-way
    g_worker = std::thread([o] {
        Result r = extract_everything(o, g_progress);
        g_result = std::move(r);
        g_over = true;
    });
}

// ------------------------------------------------------------------ drawing
void text(const ImVec4& c, const std::string& s) { ImGui::PushStyleColor(ImGuiCol_Text, c); ImGui::PushTextWrapPos(0); ImGui::TextUnformatted(s.c_str()); ImGui::PopTextWrapPos(); ImGui::PopStyleColor(); }
bool big_button(const char* label, ImVec2 size, bool yellow, bool enabled = true) {
    if (yellow) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(1.0f, 0.82f, 0.05f, 1)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.89f, 0.30f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.93f, 0.74f, 0.0f, 1)); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.03f, 0.05f, 0.25f, 1));
    }
    ImGui::BeginDisabled(!enabled);
    ImGui::PushFont(g_bold, yellow ? 21.f : 17.f);
    bool hit = ImGui::Button(label, size);
    ImGui::PopFont();
    ImGui::EndDisabled();
    if (yellow) ImGui::PopStyleColor(4);
    return hit;
}
void heading(const char* number, const char* s) {
    ImGui::Spacing(); ImGui::Spacing();
    float r = 13 * g_scale;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled({p.x + r, p.y + r}, r, IM_COL32(255, 210, 12, 255), 32);
    ImGui::PushFont(g_bold, 17.f);
    ImVec2 t = ImGui::CalcTextSize(number);
    ImGui::GetWindowDrawList()->AddText({p.x + r - t.x / 2, p.y + r - t.y / 2}, IM_COL32(8, 14, 64, 255), number);
    ImGui::PopFont();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + 10 * g_scale);
    ImGui::PushFont(g_bold, 19.f);
    ImGui::TextUnformatted(s);
    ImGui::PopFont();
    ImGui::Dummy({1, 2 * g_scale});
}
std::string gigabytes(uint64_t b) { return b < 995000000ull ? fmt("%.0f MB", double(b) / 1e6) : fmt("%.1f GB", double(b) / 1e9); }

void page_setup() {
    const float w = ImGui::GetContentRegionAvail().x, bw = 190 * g_scale, bh = 40 * g_scale;
    if (g_result.message.size() && !g_result.ok) { ImGui::Spacing(); text(kBad, g_result.message); }

    heading("1", "Your Sonic Riders disc image");
    if (big_button("Choose the file...", {bw, bh}, false)) pick_image(dialog(false));
    ImGui::SameLine(0, 14 * g_scale);
    ImGui::BeginGroup();
    if (g_image.empty()) text(kDim, "An .iso, .gcm, .rvz or .wia file of your own GameCube disc.\nYou can also drop it on this window.");
    else {
        text(kText, utf8(g_image.filename().wstring()));
        if (g_checking) text(kDim, "Checking...");
        else text(g_check.ok ? kGood : kBad, g_check.text);
    }
    ImGui::EndGroup();

    heading("2", "Where the files should go");
    if (big_button("Choose the folder...", {bw, bh}, false)) { auto p = dialog(true); if (!p.empty()) g_folder = p; }
    ImGui::SameLine(0, 14 * g_scale);
    ImGui::BeginGroup();
    uint64_t space = 0;
    if (g_folder.empty()) text(kDim, "Pick any folder. A new folder called\n\"Sonic Riders extracted\" is made inside it.");
    else {
        std::error_code e;
        auto s = fs::space(g_folder, e);
        space = e ? 0 : uint64_t(s.available);
        text(kText, utf8(g_folder.wstring()));
        text(e ? kBad : space < needed() ? kBad : kDim, e ? "This folder can't be used." : gigabytes(space) + " free there");
    }
    ImGui::EndGroup();

    heading("3", "What you want");
    const float half = (w - 14 * g_scale) / 2;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {4 * g_scale, 4 * g_scale});
    const bool two = w > 640 * g_scale;
    float left = ImGui::GetCursorPosX();
    for (int i = 0; i < kCategories; ++i) {
        if (two && i % 2) ImGui::SameLine(left + half + 14 * g_scale);
        ImGui::PushID(i);
        ImGui::BeginGroup();
        ImGui::PushFont(g_bold, 16.f);
        ImGui::BeginDisabled(!usable(i));
        ImGui::Checkbox(kCategoryInfo[i].title, &g_on[i]);
        ImGui::EndDisabled();
        ImGui::PopFont();
        ImGui::Indent(33 * g_scale);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + (two ? half : w) - 40 * g_scale);
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::PushFont(nullptr, 14.f);
        ImGui::TextWrapped("%s (about %s)", kCategoryInfo[i].detail, gigabytes(uint64_t(kCategoryInfo[i].megabytes) * 1000000).c_str());
        ImGui::PopFont();
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::Unindent(33 * g_scale);
        ImGui::EndGroup();
        ImGui::PopID();
    }
    if (two) {  // beside the last tick box
        ImGui::SameLine(left + half + 14 * g_scale);
        ImGui::BeginGroup();
    }
    if (big_button(g_game.empty() ? "Add my Riders Rebuilt folder..." : "Riders Rebuilt folder added", {260 * g_scale, 34 * g_scale}, false)) {
        auto p = dialog(true, L"Pick the folder with your Riders Rebuilt game");
        if (!p.empty()) { g_game_wrong = !is_game_folder(p); g_game = g_game_wrong ? fs::path() : p; }
    }
    ImGui::PushFont(nullptr, 14.f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + (two ? half : w) - 8 * g_scale);
    ImGui::PushStyleColor(ImGuiCol_Text, g_game_wrong ? kBad : kDim);
    ImGui::TextWrapped("%s", g_game_wrong ? "That folder has no Riders Rebuilt content. Pick the folder the game is in." : "Not needed. It adds Silver and Blaze, if the game built them from your Zero Gravity disc.");
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    if (two) ImGui::EndGroup();
    ImGui::PopStyleVar();

    ImGui::Spacing(); ImGui::Spacing();
    const bool room = g_folder.empty() || space >= needed();
    const bool ready = g_check.ok && !g_checking && !g_folder.empty() && chosen() && room && space;
    if (big_button("Take it all out", {260 * g_scale, 54 * g_scale}, true, ready)) { g_result = {}; start(); }
    ImGui::SameLine(0, 16 * g_scale);
    ImGui::BeginGroup();
    ImGui::Dummy({1, 5 * g_scale});
    text(room ? kText : kBad, "Needs about " + gigabytes(needed()) + (room ? "" : ". There isn't enough free space in that folder."));
    text(kDim, !g_check.ok ? "First choose your disc image." : g_folder.empty() ? "Now choose a folder." : !chosen() ? "Tick at least one thing." : "Takes a few minutes.");
    ImGui::EndGroup();
}

void page_running() {
    ImGui::Dummy({1, 30 * g_scale});
    ImGui::PushFont(g_bold, 24.f);
    ImGui::TextUnformatted(g_progress.cancel ? "Stopping..." : g_progress.all_items ? "Taking your disc apart" : "Looking at every file on the disc");
    ImGui::PopFont();
    ImGui::Spacing();
    // finding everything is the first tenth of the bar
    double p = std::min(1.0, double(g_progress.done) / double(std::max<uint64_t>(1, g_progress.total)));
    p = g_progress.all_items ? .1 + .9 * p : .1 * p;
    static double shown;
    if (p < shown - .2) shown = 0;
    shown = std::max(shown, p);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(1.0f, 0.82f, 0.05f, 1));
    ImGui::ProgressBar(float(shown), {-1, 30 * g_scale}, "");
    ImGui::PopStyleColor();
    std::string line = fmt("%d%%", int(shown * 100));
    if (g_progress.all_items) line += fmt("   -   %u of %u files made", g_progress.items.load(), g_progress.all_items.load());
    double s = seconds();
    line += fmt("   -   %d:%02d", int(s) / 60, int(s) % 60);
    text(kText, line);
    // the name of the file being made: long ones keep their end, on one line
    std::string now = g_progress.said();
    while (now.size() > 8 && ImGui::CalcTextSize(("..." + now).c_str()).x > ImGui::GetContentRegionAvail().x) now.erase(0, 4);
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextUnformatted((now.size() < g_progress.said().size() ? "..." + now : now).c_str());
    ImGui::PopStyleColor();
    ImGui::Dummy({1, 24 * g_scale});
    if (big_button("Stop", {190 * g_scale, 44 * g_scale}, false, !g_progress.cancel)) g_progress.cancel = true;
    ImGui::Dummy({1, 20 * g_scale});
    text(kDim, "You can keep using your computer. Movies take the longest, so the bar can stand still near the end.");
}

void page_done() {
    ImGui::Dummy({1, 24 * g_scale});
    ImGui::PushFont(g_bold, 26.f);
    ImGui::TextUnformatted(g_result.ok ? "All done!" : g_result.cancelled ? "Stopped" : "It stopped early");
    ImGui::PopFont();
    ImGui::Spacing();
    if (!g_result.ok) text(kBad, g_result.message);
    else text(kGood, fmt("%u files of the disc were taken apart in %d:%02d.", g_result.files, int(g_result.seconds) / 60, int(g_result.seconds) % 60));
    ImGui::Spacing();
    if (g_result.files) {
        text(kText, fmt("%u things were converted, and %s were written.", g_result.converted, gigabytes(g_result.bytes).c_str()));
        if (g_result.raw_only) text(kText, fmt("%u small parts could only be kept in the game's own format.", g_result.raw_only));
        if (g_result.not_reached) text(kText, fmt("%u things were still to do.", g_result.not_reached));
        if (g_result.failed) text(kBad, fmt("%u things didn't work (a damaged disc image?).", g_result.failed));
        text(kDim, "index.csv in the folder lists every single thing, and says why something was not converted.");
    }
    ImGui::Dummy({1, 16 * g_scale});
    if (big_button("Open the folder", {260 * g_scale, 54 * g_scale}, true, !g_result.folder.empty())) ShellExecuteW(g_wnd, L"open", g_result.folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    ImGui::SameLine(0, 14 * g_scale);
    if (big_button("Back", {130 * g_scale, 54 * g_scale}, false)) { g_page = kSetup; g_result = {}; }
    ImGui::Dummy({1, 14 * g_scale});
    text(kDim, "The 3D models (.glb) open in Blender: File > Import > glTF 2.0.");
}

void draw() {
    const ImGuiViewport* v = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(v->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {28 * g_scale, 18 * g_scale});
    ImGui::Begin("main", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    const float logo = 112 * g_scale;
    if (g_logo) { ImGui::Image((ImTextureID)(intptr_t)g_logo, {logo, logo}); ImGui::SameLine(0, 20 * g_scale); }
    ImGui::BeginGroup();
    ImGui::Dummy({1, 12 * g_scale});
    ImGui::PushFont(g_bold, 30.f);
    ImGui::TextUnformatted("Asset Explorer");
    ImGui::PopFont();
    text(kText, "Gets everything out of your own Sonic Riders disc: 3D models, pictures, music and more.");
    text(kYellow, "The files are for your personal use. Please don't share them.");
    ImGui::EndGroup();
    if (g_page == kSetup) page_setup();
    else if (g_page == kRunning) page_running();
    else page_done();
    ImGui::Dummy({1, 8 * g_scale});
    ImGui::PushFont(nullptr, 13.f);
    text(kDim, "Everything stays on your computer. Your disc image is never changed. Part of Riders Rebuilt, a free fan project; not made or endorsed by SEGA.");
    ImGui::PopFont();

    if (g_ask_close) { ImGui::OpenPopup("Stop and close?"); g_ask_close = false; }
    ImGui::SetNextWindowPos({v->Size.x / 2, v->Size.y / 2}, ImGuiCond_Always, {.5f, .5f});
    if (ImGui::BeginPopupModal("Stop and close?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextUnformatted("It isn't finished yet. Stop and close?");
        ImGui::Spacing();
        if (big_button("Stop and close", {170 * g_scale, 40 * g_scale}, false)) { g_progress.cancel = true; g_quit = true; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (big_button("Keep going", {150 * g_scale, 40 * g_scale}, true)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}

// ------------------------------------------------------------------ the window
void make_target() { ID3D11Texture2D* b = nullptr; if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&b)))) { g_dev->CreateRenderTargetView(b, nullptr, &g_rtv); b->Release(); } }
void drop_target() { if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; } }

LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return 1;
    switch (m) {
    case WM_SIZE: if (g_swap && w != SIZE_MINIMIZED) { drop_target(); g_swap->ResizeBuffers(0, LOWORD(l), HIWORD(l), DXGI_FORMAT_UNKNOWN, 0); make_target(); } return 0;
    case WM_GETMINMAXINFO: { auto* i = reinterpret_cast<MINMAXINFO*>(l); i->ptMinTrackSize = {LONG(560 * g_scale), LONG(480 * g_scale)}; return 0; }
    case WM_DPICHANGED: {
        g_scale = float(HIWORD(w)) / 96; g_new_scale = true;
        auto* r = reinterpret_cast<RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DROPFILES: {
        wchar_t p[32768];
        if (g_page == kSetup && DragQueryFileW(HDROP(w), 0, p, 32768)) { std::error_code e; if (fs::is_directory(p, e)) g_folder = p; else pick_image(p); }
        DragFinish(HDROP(w));
        return 0;
    }
    case WM_CLOSE: if (g_page == kRunning) g_ask_close = true; else g_quit = true; return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void style() {
    ImGuiStyle s;
    ImGui::StyleColorsDark(&s);
    s.WindowBorderSize = 0; s.FrameRounding = 8; s.PopupRounding = 10; s.ScrollbarSize = 16; s.ItemSpacing = {10, 7}; s.FramePadding = {12, 8}; s.ScrollbarRounding = 8;
    s.ScaleAllSizes(g_scale);
    s.FontScaleDpi = g_scale;
    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.035f, 0.085f, 0.215f, 1); c[ImGuiCol_PopupBg] = ImVec4(0.05f, 0.11f, 0.27f, 1); c[ImGuiCol_Text] = kText; c[ImGuiCol_TextDisabled] = kDim;
    c[ImGuiCol_FrameBg] = ImVec4(0.09f, 0.19f, 0.42f, 1); c[ImGuiCol_FrameBgHovered] = ImVec4(0.12f, 0.27f, 0.56f, 1); c[ImGuiCol_FrameBgActive] = ImVec4(0.14f, 0.33f, 0.66f, 1);
    c[ImGuiCol_Button] = ImVec4(0.05f, 0.42f, 0.86f, 1); c[ImGuiCol_ButtonHovered] = ImVec4(0.12f, 0.53f, 0.97f, 1); c[ImGuiCol_ButtonActive] = ImVec4(0.04f, 0.35f, 0.74f, 1);
    c[ImGuiCol_CheckMark] = kYellow; c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0); c[ImGuiCol_ScrollbarGrab] = ImVec4(0.16f, 0.32f, 0.62f, 1);
    c[ImGuiCol_NavCursor] = kYellow; c[ImGuiCol_TitleBgActive] = ImVec4(0.05f, 0.30f, 0.62f, 1);
    ImGui::GetStyle() = s;
}

void load_logo() {
    HRSRC r = FindResourceW(nullptr, L"LOGO", RT_RCDATA);
    if (!r) return;
    int w, h, n;
    uint8_t* px = stbi_load_from_memory(static_cast<const uint8_t*>(LockResource(LoadResource(nullptr, r))), int(SizeofResource(nullptr, r)), &w, &h, &n, 4);
    if (!px) return;
    // smaller copies, so that it stays smooth when it is drawn small
    std::vector<std::vector<uint8_t>> mips{{px, px + size_t(w) * h * 4}};
    stbi_image_free(px);
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    for (int a = w, b = h; a > 1 && b > 1; a /= 2, b /= 2) {
        std::vector<uint8_t> o(size_t(a / 2) * (b / 2) * 4);
        const auto& s = mips.back();
        for (int y = 0; y < b / 2; ++y) for (int x = 0; x < a / 2; ++x) {
            unsigned sum[4]{}, al = 0;
            for (int q = 0; q < 4; ++q) { const uint8_t* t = &s[4 * (size_t(2 * y + q / 2) * a + 2 * x + q % 2)]; al += t[3]; for (int k = 0; k < 3; ++k) sum[k] += t[k] * t[3]; }
            uint8_t* d = &o[4 * (size_t(y) * (a / 2) + x)];
            for (int k = 0; k < 3; ++k) d[k] = uint8_t(al ? sum[k] / al : 0);
            d[3] = uint8_t(al / 4);
        }
        mips.push_back(std::move(o));
    }
    for (size_t i = 0; i < mips.size(); ++i) data.push_back({mips[i].data(), UINT(std::max(1, w >> i)) * 4, 0});
    D3D11_TEXTURE2D_DESC d{UINT(w), UINT(h), UINT(mips.size()), 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    ID3D11Texture2D* t = nullptr;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, data.data(), &t))) { g_dev->CreateShaderResourceView(t, nullptr, &g_logo); t->Release(); }
}

void save_picture(const std::wstring& file) {
    ID3D11Texture2D *b = nullptr, *c = nullptr;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&b)))) return;
    D3D11_TEXTURE2D_DESC d;
    b->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &c))) {
        g_ctx->CopyResource(c, b);
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(g_ctx->Map(c, 0, D3D11_MAP_READ, 0, &m))) {
            Picture p{d.Width, d.Height, Buffer(size_t(d.Width) * d.Height * 4)};
            for (UINT y = 0; y < d.Height; ++y) std::memcpy(&p.rgba[size_t(y) * d.Width * 4], static_cast<uint8_t*>(m.pData) + size_t(y) * m.RowPitch, size_t(d.Width) * 4);
            for (size_t i = 3; i < p.rgba.size(); i += 4) p.rgba[i] = 255;
            g_ctx->Unmap(c, 0);
            Buffer o = png(p);
            if (FILE* f = _wfopen(file.c_str(), L"wb")) { fwrite(o.data(), 1, o.size(), f); fclose(f); }
        }
        c->Release();
    }
    b->Release();
}
}  // namespace

int APIENTRY wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSEXW wc{sizeof wc, CS_CLASSDC, proc, 0, 0, inst, LoadIconW(inst, L"APPICON"), LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, L"RidersAssetExplorer", nullptr};
    wc.hIconSm = static_cast<HICON>(LoadImageW(inst, L"APPICON", IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    RegisterClassExW(&wc);
    const bool hidden = !env(L"AE_HIDDEN").empty();
    POINT at{};
    GetCursorPos(&at);
    HMONITOR mon = MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof mi, {}, {}, 0};
    GetMonitorInfoW(mon, &mi);
    g_wnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"Asset Explorer", WS_OVERLAPPEDWINDOW, mi.rcWork.left, mi.rcWork.top, 100, 100, nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return 1;
    g_scale = float(GetDpiForWindow(g_wnd)) / 96;
    int ww = std::min<int>(int(880 * g_scale), mi.rcWork.right - mi.rcWork.left), wh = std::min<int>(int(900 * g_scale), mi.rcWork.bottom - mi.rcWork.top);
    if (!env(L"AE_SIZE").empty()) swscanf(env(L"AE_SIZE").c_str(), L"%dx%d", &ww, &wh);
    SetWindowPos(g_wnd, nullptr, (mi.rcWork.left + mi.rcWork.right - ww) / 2, (mi.rcWork.top + mi.rcWork.bottom - wh) / 2, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_wnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = g_wnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = E_FAIL;
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
        if (FAILED(hr)) hr = D3D11CreateDeviceAndSwapChain(nullptr, t, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, nullptr, &g_ctx);
    if (FAILED(hr)) { MessageBoxW(g_wnd, L"The window can't be drawn: Direct3D 11 is missing. Please update your graphics driver.", L"Asset Explorer", MB_ICONERROR); return 1; }
    make_target();
    if (!hidden) { ShowWindow(g_wnd, SW_SHOWDEFAULT); UpdateWindow(g_wnd); }

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    auto font = [&](const wchar_t* n) -> ImFont* { std::string p = utf8(win) + "\\Fonts\\" + utf8(n); return GetFileAttributesA(p.c_str()) == INVALID_FILE_ATTRIBUTES ? nullptr : io.Fonts->AddFontFromFileTTF(p.c_str(), 16.f); };
    g_font = font(L"segoeui.ttf");
    if (!g_font) g_font = io.Fonts->AddFontDefault();
    g_bold = font(L"segoeuib.ttf");
    if (!g_bold) g_bold = g_font;
    style();
    ImGui::GetStyle().FontSizeBase = 16.f;
    ImGui_ImplWin32_Init(g_wnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    load_logo();

    for (int i = 0; i < kCategories; ++i) g_on[i] = true;
    std::string only = utf8(env(L"AE_ONLY"));
    if (!only.empty()) for (int i = 0; i < kCategories; ++i) g_on[i] = ("," + only + ",").find(std::string(",") + kCategoryInfo[i].key + ",") != std::string::npos;
    std::vector<wchar_t> self(32768);
    GetModuleFileNameW(nullptr, self.data(), DWORD(self.size()));
    g_extras = fs::path(self.data()).parent_path() / L"Riders Rebuilt content";
    if (!is_game_folder(g_extras)) g_extras.clear();
    if (is_game_folder(env(L"AE_GAME"))) g_game = env(L"AE_GAME");
    pick_image(env(L"AE_IMAGE"));
    g_folder = env(L"AE_FOLDER");
    const bool auto_start = !env(L"AE_START").empty();
    const double cancel_at = _wtof(env(L"AE_CANCEL").c_str()), shot_at = _wtof(env(L"AE_SHOT_AT").c_str());
    const std::wstring shot = env(L"AE_SHOT");
    bool started = false;
    int rest = 0;
    g_start = std::chrono::steady_clock::now();
    const auto opened = g_start;

    while (true) {
        MSG msg;
        bool idle = g_page != kRunning && !g_checking && shot.empty();
        if (idle) MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);
        bool end = false;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); end |= msg.message == WM_QUIT; }
        if (end) break;
        if (g_checker.joinable() && !g_checking) { g_checker.join(); g_check = g_new_check; }
        if (auto_start && !started && !g_checking && g_check.ok) { started = true; start(); }
        if (g_page == kRunning && cancel_at > 0 && seconds() > cancel_at) g_progress.cancel = true;
        if (g_page == kRunning && g_over) {
            g_worker.join();
            SetThreadExecutionState(ES_CONTINUOUS);
            // problems that are fixed on the first page (wrong disc, no space) go back there
            g_page = !g_result.ok && !g_result.cancelled && !g_result.files ? kSetup : kDone;
            if (GetForegroundWindow() != g_wnd && !hidden) { FLASHWINFO f{sizeof f, g_wnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 0, 0}; FlashWindowEx(&f); }
        }
        if (g_quit && g_page != kRunning) break;
        if (g_new_scale) { g_new_scale = false; style(); ImGui::GetStyle().FontSizeBase = 16.f; }
        if (!g_rtv) { Sleep(20); continue; }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        draw();
        ImGui::Render();
        const float clear[4]{0.035f, 0.085f, 0.215f, 1};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        if (!shot.empty() && (shot_at > 0 ? std::chrono::duration<double>(std::chrono::steady_clock::now() - opened).count() > shot_at : (started && g_page != kRunning && ++rest > 5) || (!started && !g_checker.joinable() && !g_image.empty() && !g_check.ok))) { save_picture(shot); g_progress.cancel = true; if (g_page == kRunning) g_worker.join(); break; }
        if (FAILED(g_swap->Present(1, 0)) || hidden || IsIconic(g_wnd)) Sleep(30);
    }
    if (g_checker.joinable()) g_checker.join();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return started && !g_result.ok ? 1 : 0;
}
