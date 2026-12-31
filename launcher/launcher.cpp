/* Sonic Riders launcher (Windows): a small window in front of the native port.
 *
 * It holds no game code and no game data, so it can ship ready-made in the release zip. It lives in the
 * port's root folder (next to setup\, build\, baserom\, saves\, mods\) and:
 *   - checks what is there (game built, disc image linked, saves, graphics card),
 *   - "Install and play" the first time: asks for the disc image and runs setup\setup.ps1 for the PC build,
 *     with its steps as a progress bar,
 *   - edits saves\settings.ini (the in-game F1 menu's settings) and mods\mods.ini (order and on/off),
 *   - starts and stops build\host-mingw\sonicriders.exe.
 * As "Install Sonic Riders (Switch|Android).exe" it is the installer for those builds (installer mode below).
 * Banner: launcher\banner.jpg, public fan art chosen by the project owner (not from the game).
 * Win32 + Direct3D 11 + Dear ImGui, linked statically (tools/build_launcher.py). */
#include "installer_layout.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <winioctl.h>
#include <wincodec.h>
#include <d2d1_3.h>
#include <dwrite.h>
#include <winsock2.h>  /* the PS5 installer looks for consoles on the network */
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <map>
#include <memory>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <bcrypt.h>
#include "../runtime/src/update_core.h"  /* newest release on GitHub (WinHTTP) */
#include "../runtime/src/save_import.h"   /* Import save (the Play page) */
#include "imgui.h"
#include "imgui_internal.h"  /* gradients on rounded shapes (the Custom Music page) */
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {

/* ---------------------------------------------------------------- paths and small helpers */

std::wstring g_root;  /* the folder the launcher lives in (the port's root) */

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
std::string narrow(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::wstring path(const wchar_t* rel) { return g_root + L"\\" + rel; }
bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool is_dir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
std::string read_text(const std::wstring& p) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return "";
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}
bool write_text(const std::wstring& p, const std::string& s) {
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (!f) return false;
    fwrite(s.data(), 1, s.size(), f);
    fclose(f);
    return true;
}
std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> v;
    size_t a = 0;
    while (a <= s.size()) {
        size_t b = s.find('\n', a);
        if (b == std::string::npos) b = s.size();
        std::string l = s.substr(a, b - a);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (b < s.size() || !l.empty()) v.push_back(l);
        a = b + 1;
    }
    return v;
}
void open_in_explorer(const std::wstring& p) { ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

/* the first *.iso in baserom\ (setup links the player's disc image there) */
std::wstring find_disc() {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(path(L"baserom\\*.iso").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return L"";
    FindClose(h);
    return path(L"baserom\\") + fd.cFileName;
}

/* ---------------------------------------------------------------- settings.ini (shared with the game) */

/* the keys and meanings of runtime/src/settings.{h,c}; unknown keys are kept as they are */
struct Settings {
    int screen = 0;       /* 0 4:3, 1 16:9 widescreen, 3 fit window (2 was removed: reads as 1) */
    int show_fps = 0;
    int fullscreen = 0;
    int framerate = 1;    /* 0 60 fps, 1 auto, 2 30 fps */
    int pc_fps = 0;       /* pictures per second with in-between pictures: 0 = the game's own, -1 = unlimited */
    int hud_stretch = 0;
    int fov = 100;        /* 80..130 percent */
    int chaos_emerald_shop = 0;
    int pad_background = 1;  /* controllers work while the game window is not focused */
    int sharpness = 0;       /* FSR sharpening of the final picture, 0 (off)..100 percent */
    std::vector<std::pair<std::string, std::string>> other;
} g_set;
bool g_set_dirty;

int* setting_ptr(const std::string& k) {
    if (k == "screen") return &g_set.screen;
    if (k == "show_fps") return &g_set.show_fps;
    if (k == "fullscreen") return &g_set.fullscreen;
    if (k == "framerate") return &g_set.framerate;
    if (k == "pc_fps") return &g_set.pc_fps;
    if (k == "hud_stretch") return &g_set.hud_stretch;
    if (k == "fov") return &g_set.fov;
    if (k == "chaos_emerald_shop") return &g_set.chaos_emerald_shop;
    if (k == "pad_background") return &g_set.pad_background;
    if (k == "sharpness") return &g_set.sharpness;
    return nullptr;
}
void settings_load() {
    g_set = Settings();
    for (const std::string& l : split_lines(read_text(path(L"saves\\settings.ini")))) {
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        if (int* p = setting_ptr(k)) *p = atoi(v.c_str());
        else g_set.other.push_back({k, v});
    }
    if (g_set.screen == 2) g_set.screen = 3;  /* the removed "16:9 stretched"; 1 = 16:9 stays */
    if (g_set.fullscreen < 0 || g_set.fullscreen > 2) g_set.fullscreen = 1;
    g_set.hud_stretch = 0;
    g_set.fov = std::clamp(g_set.fov, 80, 130);
    g_set.sharpness = std::clamp(g_set.sharpness, 0, 100);
}
void settings_save() {
    CreateDirectoryW(path(L"saves").c_str(), nullptr);
    char b[512];
    snprintf(b, sizeof b, "screen=%d\nshow_fps=%d\nchaos_emerald_shop=%d\nfullscreen=%d\nframerate=%d\npc_fps=%d\nhud_stretch=%d\nfov=%d\n"
             "pad_background=%d\nsharpness=%d\n",
             g_set.screen, g_set.show_fps, g_set.chaos_emerald_shop, g_set.fullscreen, g_set.framerate, g_set.pc_fps,
             g_set.hud_stretch, g_set.fov, g_set.pad_background, g_set.sharpness);
    std::string s = b;
    for (auto& kv : g_set.other) s += kv.first + "=" + kv.second + "\n";
    write_text(path(L"saves\\settings.ini"), s);
    g_set_dirty = false;
}

/* ---------------------------------------------------------------- mods\mods.ini (order, "#" = off) */

/* kind: the same rules as the game's mods_kind (runtime/src/mods.c), by what the folder holds */
enum { MK_TEXTURES, MK_GEAR, MK_STAGES, MK_MUSIC, MK_OTHER, MK_COUNT };
struct Mod { std::string folder, title; bool on; int kind; };
std::vector<Mod> g_mods;
bool g_mods_dirty;

std::string mod_title(const std::string& folder) {
    std::wstring ini = path(L"mods\\") + widen(folder) + L"\\mod.ini";
    for (const std::string& l : split_lines(read_text(ini)))
        if (l.rfind("name=", 0) == 0 && l.size() > 5) return l.substr(5);
    return folder;
}
bool ieq_ascii(const std::string& a, const char* b) {
    size_t n = strlen(b);
    if (a.size() != n) return false;
    for (size_t i = 0; i < n; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}
int mod_kind(const std::string& folder) {
    const std::wstring dir = path(L"mods\\") + widen(folder);
    const std::string ini = read_text(dir + L"\\mod.ini");
    for (std::string l : split_lines(ini)) {  /* mod.ini "type = ..." wins */
        while (!l.empty() && (l[0] == ' ' || l[0] == '\t')) l.erase(0, 1);
        if (l.rfind("type", 0) != 0) continue;
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string v = l.substr(eq + 1);
        while (!v.empty() && (v[0] == ' ' || v[0] == '\t')) v.erase(0, 1);
        while (!v.empty() && (v.back() == ' ' || v.back() == '\r' || v.back() == '\t')) v.pop_back();
        static const char* const kNames[MK_COUNT] = {"textures", "gear", "stages", "music", "other"};
        for (int k = 0; k < MK_COUNT; k++)
            if (ieq_ascii(v, kNames[k])) return k;
        if (ieq_ascii(v, "characters") || ieq_ascii(v, "character")) return MK_GEAR;
    }
    int votes[MK_COUNT] = {0};
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\files\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::string n = narrow(fd.cFileName);
            if (n.empty() || n[0] == '.') continue;
            size_t l = n.size();
            if (l > 4 && ieq_ascii(n.substr(l - 4), ".adx")) votes[MK_MUSIC]++;
            else if (l > 4 && ieq_ascii(n.substr(l - 4), ".dat")) votes[MK_GEAR]++;
            else if ((n[0] == 'P' || n[0] == 'p') && l > 1) votes[MK_GEAR]++;
            else if (n[0] >= '0' && n[0] <= '9') votes[MK_STAGES]++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (is_dir(dir + L"\\gear")) votes[MK_GEAR]++;
    if (is_dir(dir + L"\\music")) votes[MK_MUSIC]++;
    if (is_dir(dir + L"\\textures")) votes[MK_TEXTURES]++;
    for (std::string l : split_lines(ini)) {
        while (!l.empty() && (l[0] == ' ' || l[0] == '\t')) l.erase(0, 1);
        if (l.size() > 6 && l[0] == '[' && (l[1] == 'g' || l[1] == 'G') && l.compare(2, 4, "ear.") == 0) { votes[MK_GEAR]++; break; }
    }
    static const int kTie[] = {MK_STAGES, MK_GEAR, MK_MUSIC, MK_TEXTURES};  /* a tie: the first of these */
    int best = MK_OTHER, most = 0;
    for (int k : kTie)
        if (votes[k] > most) most = votes[best = k];
    return best;
}
void mods_load() {
    g_mods.clear();
    std::vector<std::string> seen;
    for (std::string l : split_lines(read_text(path(L"mods\\mods.ini")))) {
        bool on = true;
        while (!l.empty() && (l[0] == ' ' || l[0] == '\t')) l.erase(0, 1);
        if (l.empty()) continue;
        if (l[0] == '#') {
            on = false;
            l.erase(0, 1);
            while (!l.empty() && l[0] == ' ') l.erase(0, 1);
        }
        if (l.empty() || !is_dir(path(L"mods\\") + widen(l))) continue;  /* comments, removed mods */
        seen.push_back(l);
        g_mods.push_back({l, mod_title(l), on, mod_kind(l)});
    }
    WIN32_FIND_DATAW fd;  /* folders not listed yet: at the end, on (as the game does) */
    HANDLE h = FindFirstFileW(path(L"mods\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
            std::string n = narrow(fd.cFileName);
            if (std::find(seen.begin(), seen.end(), n) == seen.end()) g_mods.push_back({n, mod_title(n), read_text(path(L"mods\\") + widen(n) + L"\\mod.ini").find("zg_course") == std::string::npos, mod_kind(n)});  /* a Zero Gravity course: off, R in Track Select opens it */
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}
void mods_save() {
    std::string s = "# Sonic Riders mods, applied top to bottom: when two mods replace the same file, the\n"
                    "# lower one wins. \"#\" in front of a folder name turns that mod off. (Saved by the launcher.)\n";
    for (const Mod& m : g_mods) s += (m.on ? "" : "# ") + m.folder + "\n";
    CreateDirectoryW(path(L"mods").c_str(), nullptr);
    write_text(path(L"mods\\mods.ini"), s);
    g_mods_dirty = false;
}

/* ---------------------------------------------------------------- child processes (setup, the game) */

/* runs a command line in the root folder with extra environment variables; output lines go to `sink` */
struct Child {
    HANDLE proc = nullptr;
    std::thread reader;
    std::atomic<bool> done{true};
    DWORD exit_code = 0;
};

bool start_child(Child& c, const std::wstring& cmdline, const std::vector<std::pair<std::wstring, std::wstring>>& env,
                 bool capture, bool hidden, void (*sink)(const std::string&)) {
    for (auto& e : env) SetEnvironmentVariableW(e.first.c_str(), e.second.c_str());  /* inherited by the child */
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (capture && !CreatePipe(&rd, &wr, &sa, 0)) capture = false;
    if (capture) SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {sizeof si};
    if (capture) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = wr;
        si.hStdError = wr;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    if (hidden) {
        si.dwFlags |= STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
    }
    PROCESS_INFORMATION pi = {};
    std::wstring cl = cmdline;
    BOOL ok = CreateProcessW(nullptr, &cl[0], nullptr, nullptr, capture, hidden ? CREATE_NO_WINDOW : 0, nullptr,
                             g_root.c_str(), &si, &pi);
    for (auto& e : env) SetEnvironmentVariableW(e.first.c_str(), nullptr);
    if (wr) CloseHandle(wr);
    if (!ok) {
        if (rd) CloseHandle(rd);
        return false;
    }
    CloseHandle(pi.hThread);
    c.proc = pi.hProcess;
    c.done = false;
    if (c.reader.joinable()) c.reader.join();
    c.reader = std::thread([&c, rd, sink]() {
        if (rd) {
            std::string line;
            char buf[1024];
            DWORD n;
            while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) {
                for (DWORD i = 0; i < n; i++) {
                    if (buf[i] == '\n') {
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        if (sink) sink(line);
                        line.clear();
                    } else line += buf[i];
                }
            }
            if (!line.empty() && sink) sink(line);
            CloseHandle(rd);
        }
        WaitForSingleObject(c.proc, INFINITE);
        GetExitCodeProcess(c.proc, &c.exit_code);
        c.done = true;
    });
    return true;
}
bool child_running(Child& c) { return c.proc && !c.done; }
void stop_child(Child& c) {
    if (child_running(c)) TerminateProcess(c.proc, 1);
}

/* ---------------------------------------------------------------- install (setup.ps1) */

std::mutex g_log_mx;
std::vector<std::string> g_log;    /* setup's output */
std::atomic<int> g_step{0};        /* "== N/7" */
std::string g_step_text;           /* under g_log_mx */
std::atomic<int> g_built_now{0}, g_built_all{0};  /* the build's own count: "[12/128] CC ..." */
void setup_sink(const std::string& l) {
    std::lock_guard<std::mutex> lk(g_log_mx);
    g_log.push_back(l);
    if (g_log.size() > 2000) g_log.erase(g_log.begin(), g_log.begin() + 500);
    {
        int a, b;
        if (sscanf(l.c_str(), " [%d/%d] ", &a, &b) == 2 && b > 0 && a <= b) { g_built_all = b; g_built_now = a; }
    }
    if (l.rfind("== ", 0) == 0 && l.size() > 6 && l[3] >= '1' && l[3] <= '9' && l[4] == '/') {
        g_step = l[3] - '0';
        g_step_text = l.substr(3);
    }
}

Child g_setup, g_game;
std::wstring g_disc_choice;  /* picked with "Select disc..." */
enum { INST_IDLE, INST_RUNNING, INST_DONE, INST_FAILED };
int g_install = INST_IDLE;
std::string g_status;  /* bottom bar */

std::wstring pick_disc(HWND owner) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {sizeof ofn};
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"GameCube disc image (*.iso;*.gcm;*.rvz;*.wia)\0*.iso;*.gcm;*.rvz;*.wia\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Select your Sonic Riders (USA) disc image (GXEE8P)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&ofn) ? std::wstring(file) : L"";
}

void start_install(const std::wstring& disc) {
    {
        std::lock_guard<std::mutex> lk(g_log_mx);
        g_log.clear();
        g_step_text = "Starting the setup...";
    }
    g_step = 0;
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + path(L"setup\\setup.ps1") +
                       L"\" -Target pc -NoSd -Yes -DesktopShortcut no -Iso \"" + disc + L"\"";
    if (start_child(g_setup, cmd, {{L"SR_NOPAUSE", L"1"}}, true, true, setup_sink)) {
        g_install = INST_RUNNING;
        g_status = "Installing...";
    } else {
        g_install = INST_FAILED;
        g_status = "Could not start the setup (PowerShell).";
    }
}

/* ---------------------------------------------------------------- Direct3D 11 and textures */

ID3D11Device* g_dev;
ID3D11DeviceContext* g_ctx;
IDXGISwapChain* g_swap;
ID3D11RenderTargetView* g_rtv;
std::string g_gpu_name;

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
    if (FAILED(hr))  /* no usable GPU driver: software rendering still shows the launcher */
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &sd,
                                           &g_swap, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) return false;
    create_rtv();
    /* the graphics card's name for the ready check (the first adapter: the one the game will use too) */
    IDXGIFactory1* f = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) {
        IDXGIAdapter1* a = nullptr;
        if (SUCCEEDED(f->EnumAdapters1(0, &a))) {
            DXGI_ADAPTER_DESC1 d;
            if (SUCCEEDED(a->GetDesc1(&d))) g_gpu_name = narrow(d.Description);
            a->Release();
        }
        f->Release();
    }
    return true;
}

struct Tex { ID3D11ShaderResourceView* srv = nullptr; int w = 0, h = 0; };
Tex g_banner;
Tex g_logo;  /* launcher\logo.png: the maintainer's handmade Riders Rebuilt logo (sidebar title) */

/* RGBA pixels (straight alpha) of a picture */
struct Pixels { std::vector<uint8_t> px; int w = 0, h = 0; };

/* any picture Windows can read (PNG, JPEG, GIF, BMP, ...) through WIC; the calling thread has COM */
bool decode_picture(const std::wstring& file, Pixels& out) {
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(fr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom))) {
        UINT w, h;
        conv->GetSize(&w, &h);
        out.px.resize((size_t)w * h * 4);
        out.w = (int)w;
        out.h = (int)h;
        ok = w && h && SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)out.px.size(), out.px.data()));
    }
    if (conv) conv->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    wic->Release();
    return ok;
}

/* pixels into a texture (main thread) */
Tex make_texture(const Pixels& p) {
    Tex t;
    if (!p.w || !p.h) return t;
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = (UINT)p.w;
    d.Height = (UINT)p.h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = {p.px.data(), (UINT)p.w * 4, 0};
    ID3D11Texture2D* tex = nullptr;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, &init, &tex))) {
        g_dev->CreateShaderResourceView(tex, nullptr, &t.srv);
        tex->Release();
        t.w = p.w;
        t.h = p.h;
    }
    return t;
}

Tex load_texture(const std::wstring& file) {
    Pixels p;
    return decode_picture(file, p) ? make_texture(p) : Tex();
}

/* an SVG (the release notes' charts) through Direct2D. D2D's SVG support draws shapes but skips <text>, so the
 * texts (x, y, font-size, font-weight, font-style, fill, text-anchor: what our charts use) are drawn with
 * DirectWrite on top. The calling thread has COM. */
std::string svg_attr(const std::string& tag, const char* name) {
    std::string pat = std::string(" ") + name + "=\"";
    size_t a = tag.find(pat);
    if (a == std::string::npos) return "";
    a += pat.size();
    size_t b = tag.find('"', a);
    return b == std::string::npos ? "" : tag.substr(a, b - a);
}
std::wstring utf8_to_wide(const std::string& t) {
    int n = MultiByteToWideChar(CP_UTF8, 0, t.c_str(), (int)t.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, 0, t.c_str(), (int)t.size(), &w[0], n);
    return w;
}
std::wstring svg_text(std::string t) {
    static const char* ent[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"},
                                   {"&apos;", "'"}};
    for (size_t k; (k = t.find('<')) != std::string::npos;) {  /* <tspan> and the like: their text only */
        size_t e = t.find('>', k);
        if (e == std::string::npos) break;
        t.erase(k, e - k + 1);
    }
    for (auto& e : ent)
        for (size_t k; (k = t.find(e[0])) != std::string::npos;) t.replace(k, strlen(e[0]), e[1]);
    return utf8_to_wide(t);
}
bool decode_svg(const std::wstring& file, Pixels& out) {
    std::string xml = read_text(file);
    size_t r0 = xml.find("<svg");
    if (r0 == std::string::npos) return false;
    std::string root = xml.substr(r0, xml.find('>', r0) - r0);
    float W = (float)atof(svg_attr(root, "width").c_str()), H = (float)atof(svg_attr(root, "height").c_str());
    if (W <= 0 || H <= 0) {  /* viewBox="0 0 W H" */
        float x, y;
        if (sscanf(svg_attr(root, "viewBox").c_str(), "%f %f %f %f", &x, &y, &W, &H) != 4) return false;
    }
    if (W <= 0 || H <= 0 || W > 4096 || H > 4096) return false;
    std::string family = svg_attr(root, "font-family");
    family = family.substr(0, family.find(','));
    if (family.empty()) family = "Segoe UI";
    std::wstring wfamily = utf8_to_wide(family);

    bool ok = false;
    IWICImagingFactory* wic = nullptr;
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dw = nullptr;
    IWICBitmap* bmp = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    ID2D1DeviceContext5* dc = nullptr;
    ID2D1SvgDocument* doc = nullptr;
    IStream* st = nullptr;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, xml.size());
    if (hg) {
        memcpy(GlobalLock(hg), xml.data(), xml.size());
        GlobalUnlock(hg);
        if (FAILED(CreateStreamOnHGlobal(hg, TRUE, &st))) GlobalFree(hg);
    }
    UINT w = (UINT)ceilf(W), h = (UINT)ceilf(H);
    if (st && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
        SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, (void**)&d2d)) &&
        SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dw)) &&
        SUCCEEDED(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp)) &&
        SUCCEEDED(d2d->CreateWicBitmapRenderTarget(bmp, D2D1::RenderTargetProperties(), &rt)) &&
        SUCCEEDED(rt->QueryInterface(__uuidof(ID2D1DeviceContext5), (void**)&dc)) &&
        SUCCEEDED(dc->CreateSvgDocument(st, D2D1::SizeF(W, H), &doc))) {
        dc->BeginDraw();
        dc->Clear(D2D1::ColorF(0, 0.0f));
        dc->DrawSvgDocument(doc);
        for (size_t at = 0; (at = xml.find("<text", at)) != std::string::npos;) {
            size_t te = xml.find('>', at);
            size_t ce = te == std::string::npos ? te : xml.find("</text>", te);
            if (ce == std::string::npos) break;
            std::string tag = xml.substr(at, te - at);
            std::wstring txt = svg_text(xml.substr(te + 1, ce - te - 1));
            at = ce + 7;
            float x = (float)atof(svg_attr(tag, "x").c_str()), y = (float)atof(svg_attr(tag, "y").c_str());
            float size = (float)atof(svg_attr(tag, "font-size").c_str());
            if (size <= 0) size = 16;
            std::string fw = svg_attr(tag, "font-weight"), anchor = svg_attr(tag, "text-anchor");
            DWRITE_FONT_WEIGHT weight = fw == "bold"              ? DWRITE_FONT_WEIGHT_BOLD
                                        : atoi(fw.c_str()) > 0 ? (DWRITE_FONT_WEIGHT)atoi(fw.c_str())
                                                               : DWRITE_FONT_WEIGHT_NORMAL;
            DWRITE_FONT_STYLE style =
                svg_attr(tag, "font-style") == "italic" ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
            unsigned rgb = 0;
            std::string fill = svg_attr(tag, "fill");
            if (fill.size() == 7 && fill[0] == '#') rgb = (unsigned)strtoul(fill.c_str() + 1, nullptr, 16);
            else if (fill.size() == 4 && fill[0] == '#') {
                unsigned v = (unsigned)strtoul(fill.c_str() + 1, nullptr, 16);
                rgb = ((v >> 8 & 15) * 17) << 16 | ((v >> 4 & 15) * 17) << 8 | (v & 15) * 17;
            }
            IDWriteTextFormat* fmt = nullptr;
            IDWriteTextLayout* lay = nullptr;
            ID2D1SolidColorBrush* br = nullptr;
            if (SUCCEEDED(dw->CreateTextFormat(wfamily.c_str(), nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, size,
                                               L"en-us", &fmt)) &&
                SUCCEEDED(fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP)) &&
                SUCCEEDED(dw->CreateTextLayout(txt.c_str(), (UINT32)txt.size(), fmt, 8192, 1024, &lay)) &&
                SUCCEEDED(dc->CreateSolidColorBrush(D2D1::ColorF(rgb), &br))) {
                DWRITE_TEXT_METRICS m;
                DWRITE_LINE_METRICS lm;
                UINT32 nl = 0;
                lay->GetMetrics(&m);
                lay->GetLineMetrics(&lm, 1, &nl);
                float tw = m.widthIncludingTrailingWhitespace;
                float x0 = anchor == "middle" ? x - tw / 2 : anchor == "end" ? x - tw : x;
                dc->DrawTextLayout(D2D1::Point2F(x0, y - (nl ? lm.baseline : size * 0.9f)), lay, br,
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            }
            if (br) br->Release();
            if (lay) lay->Release();
            if (fmt) fmt->Release();
        }
        if (SUCCEEDED(dc->EndDraw())) {
            out.w = (int)w;
            out.h = (int)h;
            out.px.resize((size_t)w * h * 4);
            if (SUCCEEDED(bmp->CopyPixels(nullptr, w * 4, (UINT)out.px.size(), out.px.data()))) {
                for (size_t i = 0; i < out.px.size(); i += 4) {  /* premultiplied BGRA -> RGBA */
                    uint8_t* q = &out.px[i];
                    int b = q[0], g = q[1], r = q[2], a = q[3];
                    q[0] = a ? (uint8_t)std::min(255, r * 255 / a) : 0;
                    q[1] = a ? (uint8_t)std::min(255, g * 255 / a) : 0;
                    q[2] = a ? (uint8_t)std::min(255, b * 255 / a) : 0;
                }
                ok = true;
            }
        }
    }
    if (doc) doc->Release();
    if (dc) dc->Release();
    if (rt) rt->Release();
    if (bmp) bmp->Release();
    if (dw) dw->Release();
    if (d2d) d2d->Release();
    if (wic) wic->Release();
    if (st) st->Release();
    return ok;
}

void reload_banner() {
    if (g_banner.srv) g_banner.srv->Release();
    g_banner = Tex();
    std::wstring p = path(L"launcher\\banner.jpg");
    if (exists(p)) g_banner = load_texture(p);
    if (g_logo.srv) g_logo.srv->Release();
    g_logo = Tex();
    std::wstring lp = path(L"launcher\\logo.png");
    if (exists(lp)) g_logo = load_texture(lp);
}

/* ---------------------------------------------------------------- look */

ImFont* g_font;
ImFont* g_font_bold;
ImFont* g_font_title;
ImFont* g_font_small;
ImFont* g_font_mono;  /* small labels on the Custom Music page */
float g_dpi = 1.0f;
/* ImGui 1.92 fonts scale freely: these are the sizes used (before the DPI scale) */
constexpr float kSize = 20.0f, kSizeSmall = 16.5f, kSizeTitle = 40.0f, kSizeLogo = 28.0f;

const ImU32 kGold = IM_COL32(242, 190, 60, 255);
const ImVec4 kGoldV = ImVec4(0.95f, 0.75f, 0.24f, 1.0f);
const ImVec4 kText = ImVec4(0.90f, 0.92f, 0.96f, 1.0f);
const ImVec4 kDim = ImVec4(0.58f, 0.62f, 0.72f, 1.0f);
const ImVec4 kGreen = ImVec4(0.45f, 0.85f, 0.50f, 1.0f);
const ImVec4 kRed = ImVec4(0.95f, 0.45f, 0.40f, 1.0f);
const ImU32 kBg = IM_COL32(20, 24, 36, 255);
const ImU32 kSide = IM_COL32(14, 17, 27, 255);
const ImU32 kLine = IM_COL32(48, 56, 82, 255);

void load_fonts(float dpi) {
    ImGuiIO& io = ImGui::GetIO();
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    std::string fonts = narrow(win) + "\\Fonts\\";
    auto font = [&](const char* file, bool merge_symbols) -> ImFont* {
        std::string p = fonts + file;
        if (GetFileAttributesA(p.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
        ImFont* f = io.Fonts->AddFontFromFileTTF(p.c_str(), kSize * dpi);
        /* merged after the main font: check marks, arrows, dots (Segoe UI Symbol), then emoji (Segoe UI Emoji,
         * drawn in one colour: the release notes use them) */
        for (const char* extra : {"seguisym.ttf", "seguiemj.ttf"}) {
            std::string sym = fonts + extra;
            if (f && merge_symbols && GetFileAttributesA(sym.c_str()) != INVALID_FILE_ATTRIBUTES) {
                ImFontConfig c;
                c.MergeMode = true;
                io.Fonts->AddFontFromFileTTF(sym.c_str(), kSize * dpi, &c);
            }
        }
        return f;
    };
    g_font = font("segoeui.ttf", true);
    if (!g_font) g_font = io.Fonts->AddFontDefault();
    g_font_bold = font("seguisb.ttf", true);
    if (!g_font_bold) g_font_bold = g_font;
    g_font_title = font("segoeuib.ttf", false);
    if (!g_font_title) g_font_title = g_font_bold;
    g_font_small = g_font;
    g_font_mono = font("consola.ttf", false);
    if (!g_font_mono) g_font_mono = g_font;
    io.FontDefault = g_font;
}

void apply_style(float dpi) {
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();  // Reset before scaling again on a monitor DPI change.
    s.FontSizeBase = kSize * dpi;
    s.WindowRounding = 0;
    s.FrameRounding = 3;
    s.GrabRounding = 3;
    s.ScrollbarRounding = 3;
    s.FramePadding = ImVec2(10, 7);
    s.ItemSpacing = ImVec2(10, 10);
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 0;
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kDim;
    c[ImGuiCol_WindowBg] = ImGui::ColorConvertU32ToFloat4(kBg);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = ImVec4(0.09f, 0.11f, 0.17f, 1.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.18f, 0.28f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.20f, 0.24f, 0.36f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.24f, 0.28f, 0.42f, 1.0f);
    c[ImGuiCol_Button] = ImVec4(0.15f, 0.18f, 0.28f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.21f, 0.25f, 0.38f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.26f, 0.30f, 0.45f, 1.0f);
    c[ImGuiCol_CheckMark] = kGoldV;
    c[ImGuiCol_SliderGrab] = kGoldV;
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.82f, 0.35f, 1.0f);
    c[ImGuiCol_Header] = ImVec4(0.18f, 0.21f, 0.32f, 1.0f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.26f, 0.38f, 1.0f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.26f, 0.30f, 0.44f, 1.0f);
    c[ImGuiCol_Separator] = ImGui::ColorConvertU32ToFloat4(kLine);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PlotHistogram] = kGoldV;
    s.ScaleAllSizes(dpi);
}

/* "< value >": a full-width selector stepping through options (the reference launcher's look) */
bool selector(const char* id, int* idx, const char* const* items, int n, float width) {
    bool changed = false;
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = ImGui::GetFrameHeight() * 1.25f;
    ImGui::InvisibleButton("##box", ImVec2(width, h));
    bool hov = ImGui::IsItemHovered();
    ImVec2 mp = ImGui::GetIO().MousePos;
    if (ImGui::IsItemClicked()) {
        *idx = (mp.x < p.x + width * 0.3f) ? (*idx + n - 1) % n : (*idx + 1) % n;
        changed = true;
    }
    if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) { *idx = (*idx + n - 1) % n; changed = true; }
    if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { *idx = (*idx + 1) % n; changed = true; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + h), hov ? IM_COL32(44, 52, 80, 255) : IM_COL32(36, 43, 66, 255), 3);
    float pad = ImGui::GetFontSize() * 0.8f;
    dl->AddText(ImVec2(p.x + pad, p.y + (h - ImGui::GetFontSize()) / 2), IM_COL32(170, 178, 200, 255), "<");
    dl->AddText(ImVec2(p.x + width - pad - ImGui::CalcTextSize(">").x, p.y + (h - ImGui::GetFontSize()) / 2),
                IM_COL32(170, 178, 200, 255), ">");
    const char* v = items[std::clamp(*idx, 0, n - 1)];
    ImGui::PushFont(g_font_bold, kSize * g_dpi);
    ImVec2 ts = ImGui::CalcTextSize(v);
    dl->AddText(ImVec2(p.x + (width - ts.x) / 2, p.y + (h - ts.y) / 2), IM_COL32(235, 238, 245, 255), v);
    ImGui::PopFont();
    ImGui::PopID();
    return changed;
}
void section(const char* title) {
    ImGui::PushFont(g_font_bold, kSize * g_dpi);
    ImGui::PushStyleColor(ImGuiCol_Text, kGoldV);
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}
void label(const char* t) {
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
}
void note(const char* t) {
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextWrapped("%s", t);
    ImGui::PopStyleColor();
}
void check_line(bool ok, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ok ? kGreen : kRed);
    ImGui::TextUnformatted(ok ? "\xE2\x9C\x93" : "\xE2\x9C\x97");  /* check / cross */
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextUnformatted(text.c_str());
}
bool big_button(const char* t, ImVec2 size, bool primary, bool enabled) {
    ImGui::BeginDisabled(!enabled);
    if (primary) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.92f, 0.72f, 0.24f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.80f, 0.32f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.85f, 0.65f, 0.18f, 1));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.10f, 0.10f, 0.14f, 1));
    }
    ImGui::PushFont(g_font_bold, kSize * g_dpi);
    bool r = ImGui::Button(t, size);
    ImGui::PopFont();
    if (primary) ImGui::PopStyleColor(4);
    ImGui::EndDisabled();
    return r;
}

/* ---------------------------------------------------------------- pages */

enum Page { P_PLAY, P_GRAPHICS, P_GAME, P_MODS, P_MUSIC, P_CONTROLS, P_ABOUT, P_UPDATE, P_COUNT };  /* Update: only with one */
const char* kPages[P_COUNT] = {"Play", "Graphics", "Game", "Mods", "Custom Music", "Controls", "About", "Update"};
int g_page = P_PLAY;

/* screen options: 4:3, 16:9 (back 2026-12-12, user: recording in 16:9 on an ultrawide monitor) and Fit to screen;
 * the removed "16:9 stretched" (2) reads as Fit */
const char* kScreens[] = {"4:3 (original)", "16:9", "Fit to screen"};
int screen_to_idx(int s) { return s == 0 ? 0 : s == 1 ? 1 : 2; }
int idx_to_screen(int i) { return i == 0 ? 0 : i == 1 ? 1 : 3; }
/* frame rate presets (runtime/src/settings.c settings_pc_fps_presets): 30 = the game's 30 fps mode, 60 = its own
 * pacing, the others in-between pictures (pc_fps) */
const char* kFramerates[] = {"30 FPS", "45 FPS", "60 FPS", "120 FPS", "144 FPS", "180 FPS", "240 FPS", "Unlimited"};
const int kFpsValues[] = {30, 45, 60, 120, 144, 180, 240, -1};
const int kNumFps = 8;
int fps_to_idx() {
    int v = g_set.framerate == 2 ? 30 : g_set.pc_fps == 0 ? 60 : g_set.pc_fps;
    for (int i = 0; i < kNumFps; i++)
        if (kFpsValues[i] == v) return i;
    return 2;
}
void fps_selector(const char* id, float w) {
    int i = fps_to_idx();
    if (!selector(id, &i, kFramerates, kNumFps, w)) return;
    int v = kFpsValues[i];
    if (v == 30) {
        g_set.framerate = 2;
        g_set.pc_fps = 0;
    } else {
        if (g_set.framerate == 2) g_set.framerate = 1;
        g_set.pc_fps = v == 60 ? 0 : v;
    }
    g_set_dirty = true;
}
const char* kWindow[] = {"Window", "Borderless fullscreen", "Exclusive fullscreen"};  /* setting fullscreen 0/1/2 */
const char* kOnOff[] = {"Off", "On"};

struct Ready {
    bool built, disc, saves, setup;
    bool stale;  /* a newer release zip was unpacked over this folder but the game was not rebuilt yet */
    std::wstring disc_path;
} g_ready;
/* does the file contain the text? (the game exe holds its version string "v0.8.7 (cf243a9f)") */
bool file_contains(const std::wstring& p, const std::string& text) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f || text.empty()) {
        if (f) fclose(f);
        return false;
    }
    std::vector<char> buf(4 << 20);
    size_t keep = 0, n;
    bool found = false;
    while (!found && (n = fread(buf.data() + keep, 1, buf.size() - keep, f)) > 0) {
        size_t len = keep + n;
        found = std::search(buf.begin(), buf.begin() + len, text.begin(), text.end()) != buf.begin() + len;
        keep = std::min(len, text.size() - 1);  /* a match may straddle two reads */
        memmove(buf.data(), buf.data() + len - keep, keep);
    }
    fclose(f);
    return found;
}
void refresh_ready() {
    g_ready.built = exists(path(L"build\\host-mingw\\sonicriders.exe"));
    std::string v = read_text(path(L"VERSION"));  /* the release zip's version (none in a git checkout) */
    v = v.substr(0, v.find_first_of("\r\n"));
    g_ready.stale = g_ready.built && !v.empty() && !file_contains(path(L"build\\host-mingw\\sonicriders.exe"), v);
    g_ready.disc_path = find_disc();
    g_ready.disc = !g_ready.disc_path.empty();
    g_ready.saves = exists(path(L"saves\\card_a.raw"));
    g_ready.setup = exists(path(L"setup\\setup.ps1"));
}

std::string short_path(const std::wstring& p, size_t max = 46) {
    std::string s = narrow(p);
    if (s.size() <= max) return s;
    return s.substr(0, 14) + "..." + s.substr(s.size() - (max - 17));
}

void quick_settings(float w) {
    section("QUICK SETTINGS");
    label("Screen");
    int si = screen_to_idx(g_set.screen);
    if (selector("screen", &si, kScreens, 3, w)) { g_set.screen = idx_to_screen(si); g_set_dirty = true; }
    label("Window mode");
    if (selector("window", &g_set.fullscreen, kWindow, 3, w)) g_set_dirty = true;
    label("Frame rate");
    fps_selector("fr", w);
    label("Frame counter");
    if (selector("fps", &g_set.show_fps, kOnOff, 2, w)) g_set_dirty = true;
}

/* ---------------------------------------------------------------- installer mode (Switch, Android)
 *
 * The same program, named "Install Sonic Riders (Switch).exe" or "Install Sonic Riders (Android).exe" in those
 * release zips (or SR_INSTALLER=switch|android), is a window in front of setup\setup.ps1 for that target: it asks
 * the questions the console setup asks (disc image, SD card, own icon, HOME-screen icon, Android licence and
 * install), then runs the setup unattended (-Yes plus the answers) with its steps as a progress bar. */
enum Mode { M_LAUNCHER, M_SWITCH, M_ANDROID, M_SWITCH2, M_PS5 };
int g_mode = M_LAUNCHER;
bool installer() { return g_mode != M_LAUNCHER; }
bool switch_installer() { return g_mode == M_SWITCH || g_mode == M_SWITCH2; }

struct InstallerChoices {
    std::vector<std::wstring> sd_found;  /* drives with a "switch" or "atmosphere" folder */
    std::wstring sd;                     /* chosen SD card top folder ("" = keep the .nro in build\switch\) */
    bool copy_iso = true;                /* Switch: also put the disc image on the SD card */
    bool own_icon = false;
    std::wstring icon;
    bool home_icon = false;              /* Switch: HOME-screen forwarder (needs prod.keys) */
    std::wstring keys;
    bool phone_install = true;           /* Android: install on the connected phone */
    bool license = false;                /* Android SDK License accepted */
    bool ps5_send = false;               /* PS5: also send the game to the console over FTP (optional) */
    std::wstring ps5_out;                /* PS5: the folder that gets PPSA99280 ("" = build\ps5\data\homebrew) */
    std::wstring ps5_kit;                /* PS5: a build kit file (make_buildkit.py) while none is published ("" = pinned) */
    char ps5_ip[32] = "";                /* PS5: its IP address (ADDRESS or ADDRESS:PORT) */
    bool ps5_reupload = false;           /* PS5: send the disc image even though the console has it (not saved) */
    std::vector<std::wstring> mods_off;  /* Switch: mods / texture packs (folder names) kept off the SD card */
} g_ic;

/* PS5 installer: consoles on this network (an FTP server answering on port 2121, as ftpsrv does),
 * looked for in the background so the page never waits: the PS5's counterpart of the SD card list (find_sd_cards) */
std::mutex g_ps5_mx;
std::vector<std::string> g_ps5_found;  /* addresses, under g_ps5_mx */
std::atomic<int> g_ps5_scan{0};        /* 0 not yet, 1 looking, 2 done */

void ps5_scan_thread() {
    std::vector<std::string> found;
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) == 0) {
        std::vector<uint32_t> hosts;  /* host byte order */
        ULONG size = 16384;
        std::vector<unsigned char> buf(size);
        ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        ULONG r = GetAdaptersAddresses(AF_INET, flags, nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &size);
        if (r == ERROR_BUFFER_OVERFLOW) {
            buf.resize(size);
            r = GetAdaptersAddresses(AF_INET, flags, nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &size);
        }
        for (IP_ADAPTER_ADDRESSES* a = r == NO_ERROR ? (IP_ADAPTER_ADDRESSES*)buf.data() : nullptr; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            for (IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
                uint32_t ip = ntohl(((sockaddr_in*)u->Address.lpSockaddr)->sin_addr.s_addr);
                if ((ip >> 16) == 0xA9FE) continue;  /* 169.254: no network */
                int prefix = u->OnLinkPrefixLength < 24 ? 24 : u->OnLinkPrefixLength;  /* 254 addresses at most */
                if (prefix > 30) continue;
                uint32_t mask = 0xFFFFFFFFu << (32 - prefix), net = ip & mask;
                for (uint32_t i = 1; i < ~mask; i++)
                    if (net + i != ip) hosts.push_back(net + i);
            }
        }
        for (size_t at = 0; at < hosts.size(); at += 60) {  /* a select() takes 64 sockets on Windows */
            std::vector<std::pair<SOCKET, uint32_t>> socks;
            fd_set wr, ex;
            FD_ZERO(&wr);
            FD_ZERO(&ex);
            for (size_t k = at; k < hosts.size() && k < at + 60; k++) {
                SOCKET sk = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                if (sk == INVALID_SOCKET) continue;
                u_long nb = 1;
                ioctlsocket(sk, FIONBIO, &nb);
                sockaddr_in to = {};
                to.sin_family = AF_INET;
                to.sin_port = htons(2121);
                to.sin_addr.s_addr = htonl(hosts[k]);
                connect(sk, (sockaddr*)&to, sizeof to);
                socks.push_back({sk, hosts[k]});
                FD_SET(sk, &wr);
                FD_SET(sk, &ex);
            }
            timeval tv = {0, 700000};
            if (!socks.empty() && select(0, nullptr, &wr, &ex, &tv) > 0)
                for (auto& p : socks)
                    if (FD_ISSET(p.first, &wr) && !FD_ISSET(p.first, &ex)) {
                        char t[32];
                        snprintf(t, sizeof t, "%u.%u.%u.%u", p.second >> 24, (p.second >> 16) & 255, (p.second >> 8) & 255, p.second & 255);
                        found.push_back(t);
                    }
            for (auto& p : socks) closesocket(p.first);
        }
        WSACleanup();
    }
    {
        std::lock_guard<std::mutex> lk(g_ps5_mx);
        g_ps5_found = found;
    }
    g_ps5_scan = 2;
}
/* the PS5 build kit when none is picked: a published one (setup\toolchain.json "ps5" "buildkit" has a url), else the
 * newest sonicriders-ps5-buildkit-*.zip in this folder or its build folder, where make_buildkit.py writes it */
bool ps5_kit_published() {
    std::string t = read_text(path(L"setup\\toolchain.json"));
    size_t at = t.find("\"buildkit\"", t.find("\"ps5\""));
    size_t url = at == std::string::npos ? at : t.find("\"url\"", at);
    if (url == std::string::npos) return false;
    size_t q = t.find('"', t.find(':', url) + 1);
    return q != std::string::npos && q + 1 < t.size() && t[q + 1] != '"';
}
std::wstring ps5_local_kit() {
    std::wstring best;
    FILETIME newest = {};
    for (const std::wstring& dir : {path(L""), path(L"build")}) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\sonicriders-ps5-buildkit-*.zip").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (CompareFileTime(&fd.ftLastWriteTime, &newest) > 0) {
                newest = fd.ftLastWriteTime;
                best = dir + L"\\" + fd.cFileName;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return best;
}

/* PS5: is the disc image already on the console? The FTP server is asked the size of
 * /data/homebrew/PPSA99280/SonicRiders.iso, in the background, for the address step 3 shows */
std::mutex g_iso_mx;
std::string g_iso_for;                 /* the address last asked (under g_iso_mx) */
std::atomic<int> g_iso_state{0};       /* 0 not asked, 1 asking, 2 there, 3 not there, 4 no answer */
std::atomic<long long> g_iso_size{0};

static int ftp_reply(SOCKET s, std::string* text) {  /* the reply's code (multi-line replies read whole), -1 if none */
    std::string line;
    char c;
    int code = -1;
    for (;;) {
        int n = recv(s, &c, 1, 0);
        if (n <= 0) return -1;
        if (c != '\n') { if (c != '\r') line += c; continue; }
        if (line.size() >= 4 && isdigit((unsigned char)line[0]) && isdigit((unsigned char)line[1]) &&
            isdigit((unsigned char)line[2]) && line[3] == ' ') {
            code = atoi(line.substr(0, 3).c_str());
            if (text) *text = line;
            return code;
        }
        line.clear();
    }
}

static int ftp_ask(SOCKET s, const std::string& cmd, std::string* text) {
    std::string line = cmd + "\r\n";
    if (send(s, line.data(), (int)line.size(), 0) != (int)line.size()) return -1;
    return ftp_reply(s, text);
}

void iso_probe_thread(std::string address) {
    int state = 4;
    long long size = 0;
    std::string host = address;
    int port = 2121;
    size_t colon = address.find(':');
    if (colon != std::string::npos) {
        host = address.substr(0, colon);
        port = atoi(address.c_str() + colon + 1);
    }
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) == 0) {
        SOCKET sk = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in to = {};
        to.sin_family = AF_INET;
        to.sin_port = htons((u_short)port);
        if (sk != INVALID_SOCKET && inet_pton(AF_INET, host.c_str(), &to.sin_addr) == 1) {
            u_long nb = 1;
            ioctlsocket(sk, FIONBIO, &nb);
            connect(sk, (sockaddr*)&to, sizeof to);
            fd_set wr, ex;
            FD_ZERO(&wr);
            FD_ZERO(&ex);
            FD_SET(sk, &wr);
            FD_SET(sk, &ex);
            timeval tv = {3, 0};
            if (select(0, nullptr, &wr, &ex, &tv) > 0 && FD_ISSET(sk, &wr)) {
                nb = 0;
                ioctlsocket(sk, FIONBIO, &nb);
                DWORD tmo = 4000;
                setsockopt(sk, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tmo, sizeof tmo);
                setsockopt(sk, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tmo, sizeof tmo);
                std::string text;
                if (ftp_reply(sk, nullptr) == 220) {
                    int r = ftp_ask(sk, "USER anonymous", nullptr);
                    if (r == 331) r = ftp_ask(sk, "PASS anonymous@", nullptr);
                    if (r == 230 || r == 202) {
                        ftp_ask(sk, "TYPE I", nullptr);
                        r = ftp_ask(sk, "SIZE /data/homebrew/PPSA99280/SonicRiders.iso", &text);
                        if (r == 213) {
                            state = 2;
                            size = atoll(text.c_str() + 4);
                        } else if (r == 550) {
                            state = 3;
                        }
                        ftp_ask(sk, "QUIT", nullptr);
                    }
                }
            }
        }
        if (sk != INVALID_SOCKET) closesocket(sk);
        WSACleanup();
    }
    g_iso_size = size;
    g_iso_state = state;
}
void probe_iso(const std::string& address) {
    if (g_iso_state == 1) return;
    {
        std::lock_guard<std::mutex> lk(g_iso_mx);
        g_iso_for = address;
    }
    g_iso_state = 1;
    std::thread(iso_probe_thread, address).detach();
}

void find_ps5s() {
    if (g_ps5_scan == 1) return;
    g_ps5_scan = 1;
    std::thread(ps5_scan_thread).detach();
}


void find_sd_cards() {
    g_ic.sd_found.clear();
    DWORD drives = GetLogicalDrives();
    for (int i = 2; i < 26; i++) {  /* C: and up */
        if (!(drives & (1u << i))) continue;
        std::wstring root = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
        UINT type = GetDriveTypeW(root.c_str());
        if (type != DRIVE_REMOVABLE && type != DRIVE_FIXED) continue;
        if (exists(root + L"atmosphere") || (type == DRIVE_REMOVABLE && exists(root + L"switch")))
            g_ic.sd_found.push_back(root);
    }
    if (g_ic.sd.empty() && !g_ic.sd_found.empty()) g_ic.sd = g_ic.sd_found[0];
    if (getenv("SR_INSTALLER_SD")) g_ic.sd = widen(getenv("SR_INSTALLER_SD"));  /* tests and UI pictures: a folder in place of the card */
    /* where Lockpick_RCM users keep the keys (the setup looks there too) */
    wchar_t prof[MAX_PATH];
    if (g_ic.keys.empty() && GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH) &&
        exists(std::wstring(prof) + L"\\.switch\\prod.keys"))
        g_ic.keys = std::wstring(prof) + L"\\.switch\\prod.keys";
}

std::wstring pick_folder(HWND owner, const wchar_t* title) {
    std::wstring out;
    IFileOpenDialog* d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
        DWORD o = 0;
        d->GetOptions(&o);
        d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        d->SetTitle(title);
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->Show(owner)) && SUCCEEDED(d->GetResult(&it))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                out = p;
                CoTaskMemFree(p);
            }
            it->Release();
        }
        d->Release();
    }
    return out;
}

std::wstring pick_file(HWND owner, const wchar_t* filter, const wchar_t* title) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn = {sizeof ofn};
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&ofn) ? std::wstring(file) : L"";
}

/* what keeps INSTALL from starting, or "" */
std::string installer_blocker() {
    if (!g_ready.setup) return "setup\\setup.ps1 is missing: unpack the whole zip again.";
    if (g_disc_choice.empty()) return "Select your disc image.";
    if (g_ic.own_icon && g_ic.icon.empty()) return "Pick your icon picture (or untick \"Use my own picture\").";
    if (g_mode == M_SWITCH && g_ic.home_icon && g_ic.keys.empty()) return "Pick your prod.keys (or untick the HOME-screen icon).";
    if ((g_mode == M_ANDROID || g_mode == M_SWITCH2) && !g_ic.license) return "Accept the Android SDK License to continue.";
    if (g_mode == M_PS5 && !g_ic.license) return "Accept the shader compiler licence (step 4) to continue.";
    if (g_mode == M_PS5 && g_ic.ps5_kit.empty() && !ps5_kit_published() && ps5_local_kit().empty())
        return "No PS5 build kit yet: make one (docs\\install-ps5.md) or pick it with Use a file... (step 4).";
    if (g_mode == M_PS5 && g_ic.ps5_send) {
        int a, b, c, d, port = 2121, n = 0;
        if (sscanf(g_ic.ps5_ip, "%d.%d.%d.%d%n", &a, &b, &c, &d, &n) != 4 || a > 255 || b > 255 || c > 255 || d > 255 ||
            (g_ic.ps5_ip[n] && (sscanf(g_ic.ps5_ip + n, ":%d", &port) != 1 || port < 1 || port > 65535)))
            return "Enter your PS5's IP address, like 192.168.1.20 (or untick sending it in step 3).";
    }
    return "";
}

/* a path as one quoted command-line argument: a backslash right before the closing quote would escape it
 * ("F:\" reached the setup as F:", 2026-11-09), so a path ending in one gets "." (the same folder) */
std::wstring qpath(std::wstring p) {
    if (!p.empty() && p.back() == L'\\') p += L'.';
    return L"\"" + p + L"\"";
}

/* the installer's last choices (build\launcher\last_install.txt, this PC only): the next start, and an update,
 * use them, so updating is one press (the HOME-screen icon is not made again: the installed one keeps working) */
void save_install_choices() {
    std::string s = "disc=" + narrow(g_disc_choice) + "\nsd=" + narrow(g_ic.sd) + "\ncopy_iso=" + (g_ic.copy_iso ? "1" : "0") +
                    "\nown_icon=" + (g_ic.own_icon ? "1" : "0") + "\nicon=" + narrow(g_ic.icon) +
                    "\nphone_install=" + (g_ic.phone_install ? "1" : "0") + "\nlicense=" + (g_ic.license ? "1" : "0") +
                    "\nps5_send=" + (g_ic.ps5_send ? "1" : "0") + "\nps5_ip=" + g_ic.ps5_ip + "\nps5_out=" + narrow(g_ic.ps5_out) +
                    "\nps5_kit=" + narrow(g_ic.ps5_kit) + "\n";
    std::string off;
    for (const std::wstring& m : g_ic.mods_off) off += (off.empty() ? "" : "|") + narrow(m);
    s += "mods_off=" + off + "\n";
    CreateDirectoryW(path(L"build").c_str(), nullptr);
    CreateDirectoryW(path(L"build\\launcher").c_str(), nullptr);
    write_text(path(L"build\\launcher\\last_install.txt"), s);
}
bool g_had_sd_choice = false;  /* the last install copied to an SD card (an update waits for one) */
void load_install_choices() {
    std::string t = read_text(path(L"build\\launcher\\last_install.txt"));
    if (t.empty()) return;
    for (const std::string& l : split_lines(t)) {
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
        if (k == "disc" && !v.empty() && exists(widen(v))) g_disc_choice = widen(v);
        else if (k == "sd") g_had_sd_choice = !v.empty();
        else if (k == "copy_iso") g_ic.copy_iso = v == "1";
        else if (k == "own_icon") g_ic.own_icon = v == "1";
        else if (k == "icon" && !v.empty() && exists(widen(v))) g_ic.icon = widen(v);
        else if (k == "phone_install") g_ic.phone_install = v == "1";
        else if (k == "license") g_ic.license = v == "1";
        else if (k == "ps5_send") g_ic.ps5_send = v == "1";
        else if (k == "ps5_ip") snprintf(g_ic.ps5_ip, sizeof g_ic.ps5_ip, "%s", v.c_str());
        else if (k == "ps5_out" && !v.empty() && exists(widen(v))) g_ic.ps5_out = widen(v);
        else if (k == "ps5_kit" && !v.empty() && exists(widen(v))) g_ic.ps5_kit = widen(v);
        else if (k == "mods_off") {
            g_ic.mods_off.clear();
            size_t a = 0;
            while (a <= v.size()) {
                size_t b = v.find('|', a);
                if (b == std::string::npos) b = v.size();
                if (b > a) g_ic.mods_off.push_back(widen(v.substr(a, b - a)));
                a = b + 1;
            }
        }
    }
    if (g_ic.own_icon && g_ic.icon.empty()) g_ic.own_icon = false;
}

/* ---------------------------------------------------------------- Mods on the SD card (user, 2026-12-11)
 * The Switch installer lists the mods and texture packs the SD card would hold after the install: the ones in this
 * PC's mods\ folder (the setup copies them) and the ones already in /switch/sonicriders(-switch2)/mods/ on the card.
 * An unticked one is taken off the card and not copied (setup.ps1 -SkipMods), so a big texture pack no longer makes
 * every update long. This PC keeps its own copy: ticking it again puts it back with the next install. Remembered
 * in last_install.txt, so an update keeps the choice. */
extern std::atomic<int> g_tp_state;  /* Add texture pack: 2 = a pack was just added */
struct SdMod { std::wstring name; bool on_pc = false, on_sd = false, sized = false; unsigned long long bytes = 0; };
std::mutex g_sdm_mu;
std::vector<SdMod> g_sdm;
std::wstring g_sdm_for;  /* the SD card and mode the list was read for */
std::atomic<int> g_sdm_gen{0};

std::wstring sd_game_dir() {
    std::wstring sd = g_ic.sd;
    if (!sd.empty() && sd.back() != L'\\') sd += L'\\';
    return sd + L"switch\\" + (g_mode == M_SWITCH2 ? L"sonicriders-switch2" : L"sonicriders");
}
void list_subfolders(const std::wstring& dir, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') out.push_back(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
unsigned long long folder_bytes(const std::wstring& dir) {
    unsigned long long n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) n += folder_bytes(dir + L"\\" + fd.cFileName);
        } else n += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}
void sd_mods_scan() {
    std::vector<SdMod> list;
    auto add = [&](const std::wstring& n, bool pc) {
        for (SdMod& m : list)
            if (!_wcsicmp(m.name.c_str(), n.c_str())) { (pc ? m.on_pc : m.on_sd) = true; return; }
        SdMod m; m.name = n; (pc ? m.on_pc : m.on_sd) = true;
        list.push_back(m);
    };
    std::vector<std::wstring> pc, sd;
    list_subfolders(path(L"mods"), pc);
    if (!g_ic.sd.empty()) list_subfolders(sd_game_dir() + L"\\mods", sd);
    for (const std::wstring& n : pc) add(n, true);
    for (const std::wstring& n : sd) add(n, false);
    std::sort(list.begin(), list.end(), [](const SdMod& a, const SdMod& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    int gen = ++g_sdm_gen;
    {
        std::lock_guard<std::mutex> lk(g_sdm_mu);
        g_sdm = list;
        g_sdm_for = g_ic.sd + L"|" + std::to_wstring(g_mode);
    }
    std::wstring pcdir = path(L"mods"), sddir = sd_game_dir() + L"\\mods";
    std::thread([gen, list, pcdir, sddir]() {  /* sizes: a big pack on a slow card takes a while */
        for (const SdMod& m : list) {
            unsigned long long b = folder_bytes((m.on_pc ? pcdir : sddir) + L"\\" + m.name);
            std::lock_guard<std::mutex> lk(g_sdm_mu);
            if (gen != g_sdm_gen) return;
            for (SdMod& x : g_sdm)
                if (x.name == m.name) { x.bytes = b; x.sized = true; }
        }
    }).detach();
}
bool sd_mod_off(const std::wstring& n) {
    for (const std::wstring& m : g_ic.mods_off)
        if (!_wcsicmp(m.c_str(), n.c_str())) return true;
    return false;
}
void sd_mods_ui() {
    if (g_ic.sd.empty()) return;
    std::vector<SdMod> list;
    {
        std::lock_guard<std::mutex> lk(g_sdm_mu);
        if (g_sdm_for != g_ic.sd + L"|" + std::to_wstring(g_mode)) g_sdm_for.clear();
        list = g_sdm;
    }
    static int s_tp_seen = 0;
    bool rescan = g_sdm_for.empty() || (g_tp_state == 2 && s_tp_seen != 2);  /* new card, or a pack was just added */
    s_tp_seen = g_tp_state;
    if (rescan) { sd_mods_scan(); return; }
    ImGui::Spacing();
    section("5. MODS AND TEXTURE PACKS ON THE SD CARD");
    if (getenv("SR_LAUNCHER_SHOT") && getenv("SR_INSTALLER_SD")) ImGui::SetScrollHereY(0.0f);  /* UI pictures */
    note("Untick a pack you don't want on the Switch: it is taken off the SD card and not copied, so installing and "
         "updating are quicker. Packs added on this PC stay on this PC: tick one again later to put it back.");
    if (list.empty()) note("No mods or texture packs yet.");
    for (size_t i = 0; i < list.size(); i++) {
        const SdMod& m = list[i];
        ImGui::PushID((int)i);
        bool on = !sd_mod_off(m.name);
        if (ImGui::Checkbox(narrow(m.name).c_str(), &on)) {
            auto& v = g_ic.mods_off;
            v.erase(std::remove_if(v.begin(), v.end(), [&](const std::wstring& x) { return !_wcsicmp(x.c_str(), m.name.c_str()); }), v.end());
            if (!on) v.push_back(m.name);
            save_install_choices();
        }
        char size[48];
        if (!m.sized) snprintf(size, sizeof size, "size...");
        else if (m.bytes >= (1ull << 30)) snprintf(size, sizeof size, "%.1f GB", m.bytes / 1073741824.0);
        else snprintf(size, sizeof size, "%.0f MB", m.bytes / 1048576.0 < 1 ? 1.0 : m.bytes / 1048576.0);
        const char* where = !m.on_pc ? (on ? "only on the SD card" : "only on the SD card: unticked, it is deleted from the card")
                          : m.on_sd ? (on ? "on the SD card" : "will be taken off the SD card")
                                    : (on ? "copied with the next install" : "stays on this PC only");
        ImGui::SameLine();
        ImGui::TextColored(on || m.on_pc ? kDim : ImVec4(1.0f, 0.55f, 0.45f, 1), "%s, %s", size, where);
        ImGui::PopID();
    }
    if (ImGui::SmallButton("Read the list again")) sd_mods_scan();
}

void start_installer() {
    save_install_choices();
    {
        std::lock_guard<std::mutex> lk(g_log_mx);
        g_log.clear();
        g_step_text = "Starting the setup...";
    }
    g_step = 0;
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + path(L"setup\\setup.ps1") +
                       L"\" -Yes -Iso " + qpath(g_disc_choice);
    if (switch_installer()) {
        cmd += g_mode == M_SWITCH2 ? L" -Target switch2 -AcceptAndroidSdkLicense" : L" -Target switch";
        if (g_ic.sd.empty()) cmd += L" -NoSd";
        else {
            cmd += L" -Sd " + qpath(g_ic.sd) + L" -CopyIso " + (g_ic.copy_iso ? L"yes" : L"no");
            std::wstring off;
            for (const std::wstring& m : g_ic.mods_off) off += (off.empty() ? L"" : L"|") + m;
            if (!off.empty()) cmd += L" -SkipMods \"" + off + L"\"";
        }
        if (g_mode == M_SWITCH && g_ic.home_icon) cmd += L" -HomeIcon yes -Keys " + qpath(g_ic.keys);
        else cmd += L" -HomeIcon no";
    } else if (g_mode == M_PS5) {
        cmd += L" -Target ps5 -AcceptAndroidSdkLicense";
        if (!g_ic.ps5_kit.empty()) cmd += L" -Ps5BuildKit " + qpath(g_ic.ps5_kit);
        if (!g_ic.ps5_out.empty()) cmd += L" -Out " + qpath(g_ic.ps5_out);
        if (g_ic.ps5_send && g_ic.ps5_ip[0]) cmd += L" -Ps5Ip " + widen(g_ic.ps5_ip);
        if (g_ic.ps5_send && g_ic.ps5_ip[0] && g_ic.ps5_reupload) cmd += L" -Ps5ReuploadIso";
    } else {
        cmd += L" -Target android -AcceptAndroidSdkLicense";
        if (!g_ic.phone_install) cmd += L" -Install no";
    }
    if (g_mode != M_SWITCH2 && g_ic.own_icon && !g_ic.icon.empty()) cmd += L" -Icon " + qpath(g_ic.icon);
    if (start_child(g_setup, cmd, {{L"SR_NOPAUSE", L"1"}}, true, true, setup_sink)) {
        g_install = INST_RUNNING;
        g_status = "Building...";
    } else {
        g_install = INST_FAILED;
        g_status = "Could not start the setup (PowerShell).";
    }
}

/* started by an update (--after-update): build the new version by itself with the last choices. Switch: when the
 * last install went to an SD card, wait until one is connected (card reader or hekate's USB mode), then go. */
bool g_after_update = false;
bool g_in_game = false;  /* --in-game: this window is hidden, the running game shows the progress (update_check.c) */
void free_game_files();
/* Only one of these programs updates a folder at a time: a player who closes the game during an update and starts it again would otherwise have
 * two at work on the same files. The second one leaves; its game shows the first one's progress. wait_ms: for the one this one was started by. */
bool claim_work(DWORD wait_ms) {
    static bool mine;
    if (mine) return true;
    static HANDLE m;
    if (!m) {
        std::wstring name = L"Local\\SonicRidersUpdate";
        for (wchar_t ch : g_root) name += ch == L'\\' || ch == L'/' ? L'|' : (wchar_t)towlower(ch);
        m = CreateMutexW(nullptr, FALSE, name.substr(0, 250).c_str());
    }
    const DWORD r = m ? WaitForSingleObject(m, wait_ms) : WAIT_OBJECT_0;
    return mine = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
}
HANDLE g_wait_game = nullptr;  /* the game that handed an update over: still closing */
bool game_closing() {
    if (!g_wait_game) return false;
    if (WaitForSingleObject(g_wait_game, 0) == WAIT_TIMEOUT) { g_status = "Waiting for the game to close..."; return true; }
    CloseHandle(g_wait_game);
    g_wait_game = nullptr;
    g_status.clear();
    refresh_ready();
    return false;
}
void auto_build_after_update() {
    if (g_after_update && game_closing()) return;
    if (!g_after_update || child_running(g_setup) || child_running(g_game)) return;
    if (g_mode == M_LAUNCHER) {
        g_after_update = false;
        free_game_files();
        if (!g_ready.disc) return;  /* the Play page shows Rebuild once the disc image is back */
        DeleteFileW(path(L"build\\launcher\\rebuild_after_update").c_str());
        g_page = P_PLAY;
        start_install(g_ready.disc_path);
        return;
    }
    if (!installer_blocker().empty()) { g_after_update = false; return; }  /* the page says what is missing */
    if (switch_installer() && g_had_sd_choice && g_ic.sd.empty()) {
        static DWORD last;
        if (GetTickCount() - last > 1500) {
            last = GetTickCount();
            find_sd_cards();
        }
        if (g_ic.sd.empty()) {
            g_status = "Waiting for your SD card: connect it (card reader, or hekate: Tools > USB Tools > SD Card). "
                       "The update installs by itself.";
            return;
        }
    }
    g_after_update = false;
    g_status.clear();
    start_installer();
}

/* the setup's steps and output (shared by the launcher's first install and the installer) */
void install_progress(float col, const char* title_running) {
    section(g_install == INST_FAILED ? "INSTALL FAILED" : g_install == INST_DONE ? "DONE" : title_running);
    std::string st;
    {
        std::lock_guard<std::mutex> lk(g_log_mx);
        st = g_install == INST_DONE ? "Installation completed successfully."
             : g_install == INST_FAILED ? "Installation stopped. See the build log below." : g_step_text;
    }
    float frac = g_install == INST_DONE ? 1.0f : std::min(g_step / 7.0f, 0.97f);
    ImGui::ProgressBar(frac, ImVec2(col, 0), "");
    ImGui::TextWrapped("%s", st.c_str());
    float log_h = std::clamp(ImGui::GetWindowHeight() * 0.60f, 180 * g_dpi, 480 * g_dpi);
    section("BUILD LOG");
    ImGui::BeginChild("log", ImVec2(col, log_h), ImGuiChildFlags_Borders);
    ImGui::PushFont(g_font_small, kSizeSmall * g_dpi);
    {
        std::lock_guard<std::mutex> lk(g_log_mx);
        for (const std::string& l : g_log) ImGui::TextWrapped("%s", l.c_str());
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
    ImGui::PopFont();
    ImGui::EndChild();
}

/* "Eject SD card": the safe-removal sequence for the card's volume (lock, dismount, allow removal, eject media;
 * Microsoft KB165721), on a worker thread because the lock waits for open files. Works for card readers and
 * hekate's USB mode. */
std::atomic<int> g_eject{0};  /* 0 idle, 1 running, 2 done, 3 failed */
std::string g_eject_msg;

void eject_sd(std::wstring sd) {
    if (sd.size() < 2 || sd[1] != L':') { g_eject_msg = "Not a drive letter: eject it from Windows instead."; g_eject = 3; return; }
    std::wstring vol = L"\\\\.\\" + sd.substr(0, 2);
    HANDLE h = CreateFileW(vol.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { g_eject_msg = "Could not open the SD card's drive."; g_eject = 3; return; }
    DWORD n = 0;
    bool locked = false;
    for (int i = 0; i < 20 && !locked; i++) {  /* up to 10 s while Explorer or an antivirus lets go */
        locked = DeviceIoControl(h, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &n, nullptr);
        if (!locked) Sleep(500);
    }
    if (!locked) {
        CloseHandle(h);
        g_eject_msg = "The SD card is still in use (an Explorer window or another program on it?). Close it and try again.";
        g_eject = 3;
        return;
    }
    FlushFileBuffers(h);
    DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &n, nullptr);
    PREVENT_MEDIA_REMOVAL pmr = {FALSE};
    DeviceIoControl(h, IOCTL_STORAGE_MEDIA_REMOVAL, &pmr, sizeof pmr, nullptr, 0, &n, nullptr);
    DeviceIoControl(h, IOCTL_STORAGE_EJECT_MEDIA, nullptr, 0, nullptr, 0, &n, nullptr);
    CloseHandle(h);
    /* dismounted = every write is on the card, whether or not the reader supports the eject command */
    g_eject_msg = "Safe to remove the SD card now.";
    g_eject = 2;
}

void eject_button() {
    if (g_ic.sd.empty()) return;
    int st = g_eject;
    ImGui::BeginDisabled(st == 1);
    if (ImGui::Button(st == 1 ? "Ejecting..." : "Eject SD card")) {
        g_eject = 1;
        std::thread(eject_sd, g_ic.sd).detach();
    }
    ImGui::EndDisabled();
    if (st >= 2) {
        ImGui::SameLine();
        ImGui::TextColored(st == 2 ? kGreen : kRed, "%s", g_eject_msg.c_str());
    }
}

// Open the local build output even after the SD card/phone is disconnected.
std::wstring installer_output_folder() {
    if (g_mode == M_SWITCH) return path(L"build\\switch");
    if (g_mode == M_ANDROID) return path(L"build\\android");
    if (g_mode == M_PS5) return (g_ic.ps5_out.empty() ? path(L"build\\ps5\\data\\homebrew") : g_ic.ps5_out) + L"\\PPSA99280";
    return path(L"build\\host-mingw");
}
void open_output_folder() {
    if (g_install != INST_DONE) return;
    std::wstring folder = installer_output_folder();
    bool preview = getenv("SR_LAUNCHER_UI_TEST") && getenv("SR_LAUNCHER_SHOT");
    INT_PTR result = (INT_PTR)ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr,
                                          preview ? SW_SHOWMINNOACTIVE : SW_SHOWNORMAL);
    if (result <= 32) g_status = "Could not open the output folder. See the path below.";
    if (preview) write_text(widen(std::string(getenv("SR_LAUNCHER_SHOT")) + ".open.txt"),
                            (result > 32 ? "PASS " : "FAIL ") + narrow(folder));
}
void output_folder_details() {
    if (g_install != INST_DONE) return;
    section("OUTPUT");
    std::wstring folder = installer_output_folder();
    ImGui::TextWrapped("%s", narrow(folder.substr(g_root.size() + 1)).c_str());
    ImGui::Spacing();
}

void installer_next_steps() {
    if (g_mode == M_SWITCH2) {
        section("NEXT");
        if (g_ic.sd.empty())
            ImGui::TextWrapped("Kept on this PC: copy the folder build\\switch2\\sd\\switch\\sonicriders-switch2\\ and your disc image to /switch/sonicriders-switch2/ on the SD card.");
        else
            ImGui::TextWrapped("Done. Put the SD card back in your Switch 2.");
        eject_button();
        note("Start it from the homebrew menu: hold R while starting any game, then pick Sonic Riders. In the game, hold Minus for the settings menu (Quit Game returns to the homebrew menu).");
        return;
    }
    output_folder_details();
    section("NEXT");
    if (g_mode == M_PS5) {
        if (g_ic.ps5_send && g_ic.ps5_ip[0])
            ImGui::TextWrapped("Sent to your PS5. ShadowMountPlus lists Sonic Riders on the home screen (/data/homebrew/PPSA99280).");
        else
            ImGui::TextWrapped("Copy the PPSA99280 folder (OUTPUT above) to /data/homebrew/ on the PS5 with an FTP client, with "
                               "your disc image in it as SonicRiders.iso. ShadowMountPlus then lists Sonic Riders on the home screen.");
        note("In game: press the touch pad for the settings menu. Your saves and settings stay in the game's folder on the "
             "console; updates never touch them. The build is made from your disc: keep it to yourself.");
        return;
    }
    if (switch_installer()) {
        if (g_ic.sd.empty())
            ImGui::TextWrapped("Copy build\\switch\\sonicriders.nro and your disc image to /switch/sonicriders/ on the "
                               "SD card.");
        ImGui::TextWrapped("1. Eject the SD card and put it in the Switch.");
        eject_button();
        ImGui::TextWrapped("2. Hold R while starting any game to open the Homebrew Menu, then start Sonic Riders.");
        if (g_ic.home_icon)
            ImGui::TextWrapped("3. HOME-screen icon: install NSP\\SonicRiders-HOME-icon.nsp with DBI or Goldleaf.");
        note("In game: hold Minus for the settings menu.");
    } else {
        ImGui::TextWrapped(g_ic.phone_install ? "Start Sonic Riders from the phone's app list (if the log above says "
                                                "it was installed)."
                                              : "Install the APK from build\\android\\ with adb, or run this again with "
                                                "the phone connected.");
        note("Touch controls on screen or any controller. The top-left button opens the settings menu.");
    }
}

void installer_zg();  /* Silver and Blaze on the installers' page, below */
void texpack_ui(bool switch_installer);
void import_save_section();  /* Import save, below: also on the Switch installer */
void page_installer(float w) {
    // On small windows, put the successful install's instructions before the historical log.
    if (g_install == INST_DONE && installer_layout::columns(w, g_dpi) == 1) {
        section("INSTALLATION COMPLETE");
        installer_next_steps();
        installer_zg();
        ImGui::Spacing();
        install_progress(w, "BUILDING");
        return;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(10 * g_dpi, 0));
    if (!ImGui::BeginTable("installer_columns", installer_layout::columns(w, g_dpi),
                           ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX)) {
        ImGui::PopStyleVar();
        return;
    }
    ImGui::TableNextColumn();
    float col = ImGui::GetContentRegionAvail().x;
    bool idle = g_install == INST_IDLE;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
    if (!idle) {
        install_progress(col, "BUILDING");
    } else {
        section("1. YOUR DISC IMAGE");
        ImGui::TextWrapped("Sonic Riders (USA), GXEE8P (.iso, or Dolphin's .rvz: converted to .iso first). The game is built on this PC from it: 10-40 minutes the "
                           "first time.");
        if (ImGui::Button("Select disc...")) {
            std::wstring d = pick_disc(GetActiveWindow());
            if (!d.empty()) g_disc_choice = d;
        }
        ImGui::TextWrapped("%s", g_disc_choice.empty() ? "No disc image selected" : narrow(g_disc_choice).c_str());
        ImGui::Spacing();
        if (switch_installer()) {
            section("2. SD CARD");
            ImGui::TextWrapped(g_mode == M_SWITCH2 ? "Put your Switch 2 SD card in this PC. The game goes to /switch/sonicriders-switch2/." : "Put your Switch's SD card in this PC. The game goes to /switch/sonicriders/.");
            std::string cur = g_ic.sd.empty() ? "Keep build on this PC" : narrow(g_ic.sd);
            const ImGuiStyle& st = ImGui::GetStyle();
            float btns = ImGui::CalcTextSize("Refresh").x + ImGui::CalcTextSize("Other...").x + 4 * st.FramePadding.x +
                         2 * st.ItemSpacing.x;
            ImGui::SetNextItemWidth(std::max(col - btns, 80.0f));
            if (ImGui::BeginCombo("##sd", cur.c_str())) {
                for (const std::wstring& d : g_ic.sd_found)
                    if (ImGui::Selectable((narrow(d) + "  (Switch SD card)").c_str(), d == g_ic.sd)) g_ic.sd = d;
                if (ImGui::Selectable("Keep build on this PC", g_ic.sd.empty())) g_ic.sd.clear();
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Refresh")) find_sd_cards();
            ImGui::SameLine();
            if (ImGui::Button("Other...")) {
                std::wstring f = pick_folder(GetActiveWindow(), L"Select your Switch SD card (its top folder)");
                if (!f.empty()) {
                    if (exists(f + L"\\atmosphere") || exists(f + L"\\switch")) g_ic.sd = f;
                    else MessageBoxW(GetActiveWindow(), L"That folder has no 'switch' or 'atmosphere' folder. Pick the SD "
                                     L"card's top folder.", L"Sonic Riders", MB_ICONWARNING);
                }
            }
            if (g_ic.sd.empty()) note("Output: build\\switch\\");
            if (g_ic.sd_found.empty() && g_ic.sd.empty())
                ImGui::TextColored(kDim, "No SD card found. Build locally, or insert it and press Refresh.");
            if (!g_ic.sd.empty()) {
                ImGui::Checkbox("Copy the disc image too", &g_ic.copy_iso);
                note("1.4 GB; needed once (skipped if it is already on the card).");
            }
            ImGui::Spacing();
            import_save_section();  /* onto the SD card's game (it must be installed there) */
        } else if (g_mode == M_PS5) {
            section("2. OUTPUT FOLDER");
            ImGui::TextWrapped("The game is built into a PPSA99280 folder, laid out as on the console. Copy it to /data/homebrew/ on "
                               "the PS5 (with your disc image in it as SonicRiders.iso), or let step 3 send it.");
            ImGui::BeginDisabled(!idle);
            std::wstring out_dir = g_ic.ps5_out.empty() ? path(L"build\\ps5\\data\\homebrew") : g_ic.ps5_out;
            ImGui::TextWrapped("%s\\PPSA99280", narrow(out_dir).c_str());
            if (ImGui::Button("Choose folder...")) {
                std::wstring f = pick_folder(GetActiveWindow(), L"Choose the folder for the PS5 game (it gets a PPSA99280 folder)");
                if (!f.empty()) g_ic.ps5_out = f;
            }
            if (!g_ic.ps5_out.empty()) {
                ImGui::SameLine();
                if (ImGui::Button("Use the default")) g_ic.ps5_out.clear();
            }
            note("Your disc image is linked in when it is on the same drive as this folder; otherwise add it yourself.");
            ImGui::EndDisabled();
            ImGui::Spacing();
            section("3. SEND TO YOUR PS5 (OPTIONAL)");
            ImGui::BeginDisabled(!idle);
            ImGui::Checkbox("Also send it to my PS5 over the network", &g_ic.ps5_send);
            ImGui::EndDisabled();
            if (g_ic.ps5_send) {
            ImGui::TextWrapped("A jailbroken PS5 (kstuff or etaHEN) running ShadowMountPlus and an FTP server such as ftpsrv "
                               "(port 2121), on this PC's network. The game goes to /data/homebrew/PPSA99280/.");
            static bool autofilled;
            std::vector<std::string> found;
            {
                std::lock_guard<std::mutex> lk(g_ps5_mx);
                found = g_ps5_found;
            }
            if (g_ps5_scan == 2 && !autofilled) {  /* one console found: its address, as a single SD card is picked */
                autofilled = true;
                if (found.size() == 1 && !g_ic.ps5_ip[0]) snprintf(g_ic.ps5_ip, sizeof g_ic.ps5_ip, "%s", found[0].c_str());
            }
            std::string cur = g_ic.ps5_ip[0] ? g_ic.ps5_ip : "Pick your PS5, or type its address below";
            const ImGuiStyle& st = ImGui::GetStyle();
            float btns = ImGui::CalcTextSize("Searching...").x + 2 * st.FramePadding.x + st.ItemSpacing.x;
            ImGui::SetNextItemWidth(std::max(col - btns, 80.0f));
            if (ImGui::BeginCombo("##ps5", cur.c_str())) {
                for (const std::string& f : found)
                    if (ImGui::Selectable((f + "  (PS5 FTP server)").c_str(), f == g_ic.ps5_ip))
                        snprintf(g_ic.ps5_ip, sizeof g_ic.ps5_ip, "%s", f.c_str());
                if (found.empty()) ImGui::TextDisabled("No PS5 found yet: press Find");
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(g_ps5_scan == 1);
            if (ImGui::Button(g_ps5_scan == 1 ? "Searching..." : "Find")) find_ps5s();
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!idle);
            ImGui::SetNextItemWidth(std::min(col, 260.0f * g_dpi));
            ImGui::InputTextWithHint("##ps5ip", "PS5 IP address, e.g. 192.168.1.20", g_ic.ps5_ip, sizeof g_ic.ps5_ip,
                                     ImGuiInputTextFlags_CharsNoBlank);
            note("Settings > Network > View Connection Status on the PS5 shows it. Saves and settings on the console are kept.");
            if (g_ps5_scan == 2 && found.empty() && !g_ic.ps5_ip[0])
                ImGui::TextColored(kDim, "No PS5 found. Start its FTP server and press Find, or type its address.");
            {   /* the disc image on the console: asked once the address has stayed the same for a second */
                static std::string typed;
                static double since;
                if (typed != g_ic.ps5_ip) {
                    typed = g_ic.ps5_ip;
                    since = ImGui::GetTime();
                }
                int a, b, c, d, n = 0;
                bool valid = sscanf(g_ic.ps5_ip, "%d.%d.%d.%d%n", &a, &b, &c, &d, &n) == 4 && a < 256 && b < 256 && c < 256 && d < 256;
                std::string asked;
                {
                    std::lock_guard<std::mutex> lk(g_iso_mx);
                    asked = g_iso_for;
                }
                if (valid && typed != asked && ImGui::GetTime() - since > 1.0) probe_iso(typed);
                int st = valid && typed == asked ? g_iso_state.load() : 0;
                if (st == 1) ImGui::TextColored(kDim, "Disc image on the PS5: checking...");
                else if (st == 2) {
                    ImGui::TextWrapped("Disc image on the PS5: already there (%.2f GB), so it is not sent again.",
                                       (double)g_iso_size.load() / 1e9);
                    ImGui::Checkbox("Send the disc image again (replaces the console's copy)", &g_ic.ps5_reupload);
                } else if (st == 3)
                    ImGui::TextWrapped("Disc image on the PS5: not there yet, so it is sent with the game (1.4 GB, once).");
                else if (st == 4) {
                    ImGui::TextWrapped("Disc image on the PS5: its FTP server did not say. It is sent if the console has none "
                                       "or one of another size.");
                    ImGui::Checkbox("Send the disc image again (replaces the console's copy)", &g_ic.ps5_reupload);
                }
                if (st >= 2) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Check again")) probe_iso(typed);
                }
            }
            ImGui::EndDisabled();
            }
        } else {
            section("2. YOUR PHONE");
            ImGui::TextWrapped("64-bit Android 11 or newer with Vulkan. Turn on USB debugging (Settings > About phone > "
                               "tap Build number 7 times; then Developer options > USB debugging), connect the phone by "
                               "USB and tap Allow when it asks.");
            ImGui::Checkbox("Install on the connected phone", &g_ic.phone_install);
            note("Also copies your disc image to the phone (about a minute over USB).");
            ImGui::Checkbox("I accept the Android SDK License", &g_ic.license);
            ImGui::SameLine();
            if (ImGui::SmallButton("Read it"))
                ShellExecuteW(nullptr, L"open", L"https://developer.android.com/studio/terms", nullptr, nullptr, SW_SHOWNORMAL);
            note("The first build downloads about 1.1 GB of Android tools (8 GB free space needed).");
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::TableNextColumn();
    col = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
    if (g_install == INST_DONE) {
        installer_next_steps();
        installer_zg();
    } else if (g_install == INST_RUNNING) {
        section("BUILD IN PROGRESS");
        note("You can resize this window while the build runs. The full build log is also saved in setup.log.");
    } else {
        if (g_mode == M_SWITCH2) {
            section("3. SHADER COMPILER LICENSE");
            ImGui::Checkbox("I accept the Android SDK License", &g_ic.license);
            if (ImGui::SmallButton("Read shader compiler license"))
                ShellExecuteW(nullptr, L"open", L"https://developer.android.com/studio/terms", nullptr, nullptr, SW_SHOWNORMAL);
            note("Needed once to build the Switch 2 graphics (Android NDK shader compiler, about 1 GB). Defaults: 60 fps, 2x resolution. Your saves and settings are kept on updates. Existing choices retained.");
        }
        if (g_mode == M_PS5) {
            section("4. SHADER COMPILER LICENSE");
            ImGui::Checkbox("I accept the Android SDK License", &g_ic.license);
            if (ImGui::SmallButton("Read shader compiler license"))
                ShellExecuteW(nullptr, L"open", L"https://developer.android.com/studio/terms", nullptr, nullptr, SW_SHOWNORMAL);
            note("Needed once to build the PS5 graphics (the Android NDK's shader compiler, about 1 GB, shared with the "
                 "Switch 2 and Android builds). Everything else is built on this PC: no Linux or WSL needed. Defaults: "
                 "60 fps, 2x resolution. Your saves and settings stay on the console when you update.");
            ImGui::Spacing();
            ImGui::TextUnformatted("PS5 build kit:");
            ImGui::SameLine();
            std::wstring local = g_ic.ps5_kit.empty() && !ps5_kit_published() ? ps5_local_kit() : L"";
            ImGui::TextUnformatted(!g_ic.ps5_kit.empty() ? short_path(g_ic.ps5_kit, 30).c_str()
                                   : !local.empty() ? ("found here: " + short_path(local, 24)).c_str()
                                   : ps5_kit_published() ? "downloaded with the tools" : "none yet (see below)");
            ImGui::BeginDisabled(!idle);
            if (ImGui::SmallButton("Use a file...")) {
                std::wstring f = pick_file(GetActiveWindow(), L"PS5 build kit (*.zip)\0*.zip\0All files (*.*)\0*.*\0",
                                           L"A PS5 build kit made with ps5/tools/make_buildkit.py");
                if (!f.empty()) g_ic.ps5_kit = f;
            }
            if (!g_ic.ps5_kit.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Download instead")) g_ic.ps5_kit.clear();
            }
            ImGui::EndDisabled();
            note("The game-independent PS5 parts (SDK, graphics driver, signing tool), built on Linux once for everyone. "
                 "The PS5 setup ZIP includes it (build\\sonicriders-ps5-buildkit-*.zip); Use a file... picks another.");
        }
        if (g_mode != M_SWITCH2) {
        if (g_mode == M_PS5) ImGui::Spacing();
        section(g_mode == M_PS5 ? "5. ICON (OPTIONAL)" : "3. ICON (OPTIONAL)");
        ImGui::BeginDisabled(!idle);
        ImGui::Checkbox("Use my own picture", &g_ic.own_icon);
        if (g_ic.own_icon) {
            if (ImGui::Button("Pick picture...")) {
                std::wstring f = pick_file(GetActiveWindow(),
                                           L"Pictures (*.png;*.jpg;*.jpeg;*.ico;*.bmp)\0*.png;*.jpg;*.jpeg;*.ico;*.bmp\0", L"Your icon picture (square)");
                if (!f.empty()) g_ic.icon = f;
            }
            ImGui::SameLine();
            ImGui::TextUnformatted(g_ic.icon.empty() ? "none" : short_path(g_ic.icon, 30).c_str());
        }
        note(g_mode == M_PS5 ? "Otherwise setup\\ps5-icon.png, if you put a picture there (your default), or the Sonic Riders fan "
                               "icon by cedry2kio (DeviantArt), credited in the README. Square, 512 x 512 or more looks best."
                             : "Otherwise the Sonic Riders fan icon by cedry2kio (DeviantArt), credited in the README. Square pictures of 256 x 256 or more look best.");
        if (g_mode == M_SWITCH) {
            ImGui::Spacing();
            ImGui::Checkbox("Make a HOME-screen icon", &g_ic.home_icon);
            note("A Sonic Riders icon on the HOME menu: it starts the game without holding R.");
            if (g_ic.home_icon) {
                if (ImGui::Button("Pick prod.keys...")) {
                    std::wstring f = pick_file(GetActiveWindow(), L"prod.keys\0*.keys\0All files (*.*)\0*.*\0",
                                               L"Your console's prod.keys (Lockpick_RCM_Pro)");
                    if (!f.empty()) g_ic.keys = f;
                }
                ImGui::SameLine();
                ImGui::TextUnformatted(g_ic.keys.empty() ? "none" : short_path(g_ic.keys, 30).c_str());
                note("Needs your console's prod.keys (dumped with Lockpick_RCM_Pro; read on this PC only, never copied), "
                     "and DBI or Goldleaf plus an up-to-date sys-patch (or sigpatches) to install the icon on the console.");
            }
        }
        ImGui::EndDisabled();
        }
        if (switch_installer() && idle) {
            ImGui::Spacing();
            section("4. TEXTURE PACKS (OPTIONAL)");
            texpack_ui(true);
            sd_mods_ui();
        }
        if (g_install == INST_FAILED) {
            ImGui::Spacing();
            ImGui::TextColored(kRed, "Something went wrong: the build log says what. setup.log in this folder "
                                     "has all of them (attach it to a bug report).");
            if (ImGui::Button("Try again")) g_install = INST_IDLE;
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::EndTable();
    ImGui::PopStyleVar();
}

/* ---------------------------------------------------------------- Import save (user, 2026-12-11)
 * A downloaded Sonic Riders (USA) save (.gci, .gcs or a whole memory card .raw, e.g. a 100% save) onto this game's
 * memory card, or onto a Switch / Switch 2 SD card in this PC. The card work is runtime/src/save_import.c: only the
 * Sonic Riders files with the same names are replaced, the old card is kept as card_a.before-import-<date>.raw. */
struct ImportTarget { std::string label, card; };
Saves g_imp;
std::vector<ImportTarget> g_imp_targets;
std::string g_imp_file, g_imp_msg;
bool g_imp_ok;

std::wstring pick_save_file(HWND owner) {
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW ofn = {sizeof ofn};
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Sonic Riders save (*.gci;*.gcs;*.raw)\0*.gci;*.gcs;*.raw\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrTitle = L"Select the Sonic Riders (USA) save you downloaded";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&ofn) ? std::wstring(file) : L"";
}

void import_targets() {
    g_imp_targets.clear();
    char card[1100];
    if (!installer()) {  /* the Switch / Android setup zips' launcher is not a game folder */
        card_path_of(narrow(g_root).c_str(), card, sizeof card);
        g_imp_targets.push_back({"This PC", card});
    }
    for (wchar_t d = L'D'; d <= L'Z'; d++) {  /* an SD card in the PC: <drive>:\switch\sonicriders(-switch2) */
        const wchar_t* subs[2] = {L":\\switch\\sonicriders", L":\\switch\\sonicriders-switch2"};
        for (int k = 0; k < 2; k++) {
            std::wstring dir = std::wstring(1, d) + subs[k];
            DWORD a = GetFileAttributesW(dir.c_str());
            if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) continue;
            card_path_of(narrow(dir).c_str(), card, sizeof card);
            g_imp_targets.push_back({std::string(k ? "Switch 2 SD card (" : "Switch SD card (") + (char)d + ":)", card});
        }
    }
}

void import_free() {
    for (int f = 0; f < g_imp.n; f++) free(g_imp.f[f].data);
    memset(&g_imp, 0, sizeof g_imp);
}

bool import_load(const std::string& file) {
    import_free();
    g_imp_file = file;
    if (load_save(file.c_str(), &g_imp)) return true;
    g_imp_msg = save_import_msg;
    g_imp_ok = false;
    return false;
}

void import_now(const ImportTarget& t) {
    char backup[1200], titles[400];
    g_imp_ok = import_into(&g_imp, t.card.c_str(), backup, sizeof backup) != 0;
    if (g_imp_ok) {
        save_titles(&g_imp, titles, sizeof titles);
        g_imp_msg = "Done! Put into " + t.label + ":\n" + titles;
        if (backup[0]) {
            const char* b = strrchr(backup, '\\');
            g_imp_msg += std::string("Your old memory card was kept as ") + (b ? b + 1 : backup) + ".";
        }
    } else {
        g_imp_msg = save_import_msg;
    }
    g_ready.saves = exists(path(L"saves\\card_a.raw"));
}

void import_save_section() {
    section("IMPORT A SAVE");
    ImGui::TextWrapped("Got a downloaded Sonic Riders (USA) save, for example a 100%% save? Put it on your memory card "
                       "(.gci, .gcs or a whole memory card .raw). Your old card is kept as a backup.");
    const bool busy = child_running(g_game) || child_running(g_setup);
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Import save...")) {
        std::wstring f = pick_save_file(GetActiveWindow());
        if (!f.empty() && import_load(narrow(f))) {
            import_targets();
            if (g_imp_targets.empty()) {
                g_imp_ok = false;
                g_imp_msg = "No Switch SD card with Riders Rebuilt found. Put the SD card in this PC and try again.";
            } else if (g_imp_targets.size() == 1) import_now(g_imp_targets[0]);
            else ImGui::OpenPopup("Import where");
        }
    }
    ImGui::EndDisabled();
    if (busy) ImGui::TextColored(kDim, "Close the game first.");
    if (ImGui::BeginPopup("Import where")) {
        const char* base = strrchr(g_imp_file.c_str(), '\\');
        ImGui::Text("Put %s on which memory card?", base ? base + 1 : g_imp_file.c_str());
        for (size_t i = 0; i < g_imp_targets.size(); i++)
            if (ImGui::Button((g_imp_targets[i].label + "##imp" + std::to_string(i)).c_str())) {
                import_now(g_imp_targets[i]);
                ImGui::CloseCurrentPopup();
            }
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!g_imp_msg.empty()) ImGui::TextColored(g_imp_ok ? kGreen : kRed, "%s", g_imp_msg.c_str());
}

void page_play(float w) {
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(10 * g_dpi, 0));
    if (!ImGui::BeginTable("play_columns", installer_layout::columns(w, g_dpi),
                           ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX)) {
        ImGui::PopStyleVar();
        return;
    }
    ImGui::TableNextColumn();
    float col = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
    if (g_install == INST_RUNNING || g_install == INST_FAILED) {
        install_progress(col, "INSTALLING");
    } else if (!g_ready.built) {
        section("FIRST TIME");
        ImGui::TextWrapped("The game is built on this PC from your own disc image: Sonic Riders (USA), GXEE8P. "
                           "This takes 10-30 minutes once and downloads the build tools (about 300 MB).");
        ImGui::Spacing();
        if (ImGui::Button("Select disc...")) {
            std::wstring d = pick_disc(GetActiveWindow());
            if (!d.empty()) g_disc_choice = d;
        }
        ImGui::TextWrapped("%s", g_disc_choice.empty() ? "No disc image selected" : narrow(g_disc_choice).c_str());
        if (!g_ready.setup) ImGui::TextColored(kRed, "setup\\setup.ps1 is missing: unpack the whole zip again.");
    } else {
        if (g_ready.stale && !exists(path(L"build\\launcher\\rebuild_after_update"))) {
            section("UPDATE NOT FINISHED");
            ImGui::TextColored(kGoldV, "A new version was unpacked into this folder, but the game is still the old one. "
                                       "Press FINISH UPDATE to finish (usually a few minutes; saves and settings stay).");
            ImGui::Spacing();
        }
        if (exists(path(L"build\\launcher\\rebuild_after_update"))) {
            section("UPDATED");
            ImGui::TextColored(kGoldV, "The port was updated: update the game (usually under a minute; only what changed is rebuilt).");
            if (ImGui::Button("Rebuild now") && g_ready.disc && !child_running(g_setup) && !child_running(g_game)) {
                DeleteFileW(path(L"build\\launcher\\rebuild_after_update").c_str());
                start_install(g_ready.disc_path);
            }
            ImGui::Spacing();
        }
        section("READY CHECK");
        check_line(true, "Game built (build\\host-mingw\\sonicriders.exe)");
        check_line(g_ready.disc, g_ready.disc ? "Disc image: " + short_path(g_ready.disc_path, 40)
                                              : std::string("No disc image in baserom\\ (run the install again)"));
        check_line(true, g_ready.saves ? "Saves found (saves\\card_a.raw)" : "No saves yet (made when you first save)");
        check_line(!g_gpu_name.empty(), "Graphics card: " + (g_gpu_name.empty() ? std::string("unknown") : g_gpu_name));
        std::string sum = std::string(kScreens[screen_to_idx(g_set.screen)]) + "  \xC2\xB7  " + kWindow[std::clamp(g_set.fullscreen, 0, 2)] +
                          "  \xC2\xB7  " + kFramerates[fps_to_idx()];
        check_line(true, sum);
        ImGui::Spacing();
        import_save_section();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::TableNextColumn();
    col = ImGui::GetContentRegionAvail().x;
    ImGui::BeginGroup();
    output_folder_details();
    quick_settings(col);
    ImGui::EndGroup();
    ImGui::EndTable();
    ImGui::PopStyleVar();
}

void page_graphics(float w) {
    float cw = std::min(w, 520.0f);
    section("SCREEN");
    int si = screen_to_idx(g_set.screen);
    if (selector("screen2", &si, kScreens, 3, cw)) { g_set.screen = idx_to_screen(si); g_set_dirty = true; }
    note("Fit to screen uses your window's or monitor's shape (16:9, 16:10, up to 32:9 ultrawide), shows more of "
         "the track at the sides and moves the race HUD to the edges. 16:9 always keeps a 16:9 picture, for "
         "example to record a 16:9 video on an ultrawide monitor.");
    ImGui::Spacing();
    section("FIELD OF VIEW");
    ImGui::SetNextItemWidth(cw);
    if (ImGui::SliderInt("##fov", &g_set.fov, 80, 130, "%d%%")) g_set_dirty = true;
    if (ImGui::Button("Reset to 100%")) { g_set.fov = 100; g_set_dirty = true; }
    ImGui::Spacing();
    section("SHARPNESS (AMD FSR 1)");
    ImGui::SetNextItemWidth(cw);
    if (ImGui::SliderInt("##sharp", &g_set.sharpness, 0, 100, g_set.sharpness ? "%d%%" : "Off")) g_set_dirty = true;
    note("Sharpens the final picture. When the window is bigger than the game's resolution (F1 menu > Display), "
         "FSR also does the upscaling. Off = the picture as before.");
    ImGui::Spacing();
    section("WINDOW AND FRAME RATE");
    if (selector("window2", &g_set.fullscreen, kWindow, 3, cw)) g_set_dirty = true;
    fps_selector("fr2", cw);
    note("The game always runs at its own speed. Above 60 FPS the PC draws extra pictures between the game's own "
         "for smoother motion (the monitor has to refresh that fast to show them; high rates may need a lower "
         "resolution in the game's F1 menu). Unlimited turns vsync off. "
         "F11 or Alt+Enter switches fullscreen in the game. Borderless fullscreen never changes the display mode "
         "(no black screen, quick Alt+Tab); pick Exclusive only if borderless gives you trouble.");
    bool fps = g_set.show_fps != 0;
    if (ImGui::Checkbox("Frame counter in the corner", &fps)) { g_set.show_fps = fps; g_set_dirty = true; }
}

/* a game setting the launcher has no field for (kept in g_set.other, written back as it is) */
int other_get(const char* key, int def) {
    for (auto& kv : g_set.other)
        if (kv.first == key) return atoi(kv.second.c_str());
    return def;
}
void other_set(const char* key, int v) {
    g_set_dirty = true;
    for (auto& kv : g_set.other)
        if (kv.first == key) { kv.second = std::to_string(v); return; }
    g_set.other.push_back({key, std::to_string(v)});
}
/* the characters with a folder in running-shoes\ (the game's table decides who has Running Shoes; this lists the
 * files found), read once */
std::string running_shoes_found() {
    static std::string found;
    static bool done;
    if (done) return found;
    done = true;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(path(L"running-shoes\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return found;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        found += (found.empty() ? "" : ", ") + narrow(fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

/* a game option kept in settings.ini that the launcher has no field for (g_set.other); def = the game's default
 * (runtime/src/settings.c g_settings) */
bool opt_get(const char* key, bool def) {
    for (auto& kv : g_set.other)
        if (kv.first == key) return atoi(kv.second.c_str()) != 0;
    return def;
}
void opt_set(const char* key, bool on) {
    for (auto& kv : g_set.other)
        if (kv.first == key) { kv.second = on ? "1" : "0"; g_set_dirty = true; return; }
    g_set.other.push_back({key, on ? "1" : "0"});
    g_set_dirty = true;
}
/* a checkbox for one option, its explanation as the hover tip; invert: the box shows the opposite of the key */
void opt_box(const char* label, const char* key, bool def, const char* tip, bool invert = false) {
    bool v = opt_get(key, def) != invert;
    if (ImGui::Checkbox(label, &v)) opt_set(key, v != invert);
    ImGui::SetItemTooltip("%s", tip);
}

/* The game's rules and cheats, in the same groups and order as the in-game F1 menu (Game rules, Cheats). The game
 * reads them from saves\settings.ini at its next start (user, 2026-12-12: the same choices in both places). */
void page_game(float w) {
    (void)w;
    section("RUNNING GEAR");
    {
        bool on = other_get("running_shoes", 1) != 0;
        if (ImGui::Checkbox("Running Gear", &on)) other_set("running_shoes", on);
        std::string found = running_shoes_found();
        note(("On: every character with Running Gear can pick it at Player Entry, next to the Extreme Gear. Off: nobody has it. "
              "Online rooms always have it. Files found for: " + (found.empty() ? std::string("nobody yet") : found) + ".").c_str());
        bool accel = other_get("shoes_auto_accel2", 1) != 0;
        if (ImGui::Checkbox("Auto Accelerate", &accel)) other_set("shoes_auto_accel2", accel);
        note("On: the racer runs at full pace by himself and you only steer; L or R brakes. Off: push the stick up to run.");
        bool drift = other_get("shoes_plain_drift", 0) == 0;
        if (ImGui::Checkbox("Sonic's drift animation", &drift)) other_set("shoes_plain_drift", !drift);
        note("On: Sonic shows his own drift pose while L or R is held. Off: he keeps running through the drift.");
    }
    ImGui::Spacing();
    section("SUPER SONIC AND SUPER SHADOW");
    bool ce = g_set.chaos_emerald_shop != 0;
    if (ImGui::Checkbox("Unlock the Chaos Emerald (Super Sonic, Super Shadow)", &ce)) { g_set.chaos_emerald_shop = ce; g_set_dirty = true; }
    note("Normally earned in the game. When on, it is in the gear list at once (no Shop): pick it for Sonic or Shadow. Nothing else is unlocked.");
    ImGui::Spacing();
    section("RULES");
    opt_box("Riders Rebuilt rules", "ring_cap_999", true,
            "On: the new rules (a hit takes 100 rings instead of all, dash panels and Speed Shoes add speed, and the "
            "options below). Off: the original game's rules.");
    const bool rules = opt_get("ring_cap_999", true);
    ImGui::BeginDisabled(!rules);
    opt_box("Hold up to 999 rings", "rings_999", true, "On: a racer holds up to 999 rings. Off: 100 at most.");
    ImGui::BeginDisabled(!opt_get("rings_999", true));
    opt_box("Gear levels 4 and 5", "levels_45", true, "Lv. 4 at 140 rings and Lv. 5 at 200 rings. Needs 999 rings.");
    ImGui::EndDisabled();
    opt_box("Hold to boost", "boost_hold", true, "Keep B (or X) held after boosting and the boost goes on, taking air.");
    opt_box("Auto spin", "auto_spin", true, "The spin sections spin the stick for you. Only your own racers.");
    ImGui::EndDisabled();
    opt_box("No wrong-way respawn", "ww_no_fall", true,
            "On: riding the wrong way never sends you back onto the track, with no turn-around sign or warning "
            "sound. Off: after about 5 seconds you are put back and lose your rings, as in the original. Offline races.");
    opt_box("Turbulence with Y", "turb_button", true,
            "On: you are no longer pulled into another racer's turbulence. A Y button shows when you can ride it; "
            "press Y to go in. Off: you go in by yourself, as in the original.");
    opt_box("One-tap grind", "one_tap_grind", false,
            "Off (default): press A to jump and A again in the air, as in the original. On: the jump is enough. A racer "
            "who can grind lands on the rail and holds on, as in Zero Gravity. After a ramp, still press A once in "
            "the air. Online, each player has their own choice.");
    opt_box("Prize rings", "prize_rings", true, "Rings for the Shop after a race by your place. Offline only.");
    opt_box("Choose story character", "story_choose", false,
            "Story Mode asks for your character and gear first, and you race the story with them. Up to four players can join (split screen). Offline only.");
    ImGui::Spacing();
    section("CHAOS EMERALD (SUPER SONIC, SUPER SHADOW)");
    ImGui::BeginDisabled(!rules);
    opt_box("Ring Replenish", "ring_replenish", true, "Also gain rings from tricks, rails, smashed objects and air boxes.");
    opt_box("25-ring boost", "emerald_boost_25", true, "On: a boost costs 25 rings. Off: 40 rings, as before.");
    opt_box("Start with 60 rings", "emerald_start_60", true, "On: a race starts with 60 rings. Off: 50 rings offline and 30 online, as before.");
    opt_box("Limit Break", "super_classic", false, "On: the overpowered version, much faster, for fun; pick its parts below. Off: balanced.");
    ImGui::Indent();
    ImGui::BeginDisabled(!opt_get("super_classic", false));
    opt_box("Higher speeds", "lb_speed", true, "Up to 240 km/h, boost up to 330 km/h. Levels 4 and 5 come at 200 and 300 rings instead of 120 and 180.");
    opt_box("Held boost", "lb_hold", true, "Keep B (or X) held and the boost goes on, climbing to 350 km/h. Needs Hold to boost.");
    opt_box("More ring rewards", "lb_rings", true, "Rings also come back from grinding, flying, smashed objects and spin turns, and tricks pay more. Needs Ring Replenish.");
    opt_box("Cheaper boost", "lb_cost", true, "A boost costs about 18 rings, as in the original game. Off: 25 rings (40 with the 25-ring boost off).");
    ImGui::EndDisabled();
    ImGui::Unindent();
    opt_box("Flight", "super_flight", false, "Super Sonic and Super Shadow fly off the board, except on rails, in tricks and in spin sections.");
    ImGui::EndDisabled();
    if (!rules) note("Most rules need Riders Rebuilt rules.");
    ImGui::Spacing();
    section("CHEATS (OFFLINE ONLY)");
    opt_box("Infinite air", "inf_air", false, "Your air tank stays full. With the Chaos Emerald you never drop below 100 rings.");
    opt_box("Infinite rings", "inf_rings", false, "Your rings stay at the most you can hold, so you reach the top gear level at once.");
    opt_box("No ring decrease (Chaos Emerald)", "no_ring_drain", false, "With the Chaos Emerald, boosting, hits, falls and the steady drain cost nothing.");
    opt_box("Keep gear level", "keep_level", false, "A gear level you reached stays for the rest of the race, even after you lose rings.");
    note("Cheats are never used in online races. Point at an option to read what it does.");
    ImGui::Spacing();
    section("SAVES");
    note("Your memory card and settings live in the saves folder here. Back it up before trying mods.");
    if (ImGui::Button("Open the saves folder")) {
        CreateDirectoryW(path(L"saves").c_str(), nullptr);
        open_in_explorer(path(L"saves"));
    }
}

/* ---------------------------------------------------------------- Add texture pack (Dolphin-format packs) */
/* A pack downloaded by the player (.zip / .7z / .rar / folder) becomes mods\<name>\textures + mod.ini, on the
 * player's own PC (packs are never shipped or hosted by us). Archives are unpacked with Windows' own tar.exe
 * (libarchive: zip, 7z, rar). The pack's GXEE8P folder (Dolphin's Load\Textures\GXEE8P) is the textures folder. */
std::atomic<int> g_tp_state{0};  /* 0 idle, 1 working, 2 done, 3 failed */
std::mutex g_tp_mu;
std::string g_tp_msg;
DWORD g_tp_start;
void tp_say(int st, const std::string& m) {
    std::lock_guard<std::mutex> lk(g_tp_mu);
    g_tp_msg = m;
    g_tp_state = st;
}
void rm_tree(const std::wstring& p) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((p + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            std::wstring c = p + L"\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) rm_tree(c);
            else { SetFileAttributesW(c.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(c.c_str()); }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(p.c_str());
}
bool copy_tree(const std::wstring& from, const std::wstring& to) {
    CreateDirectoryW(to.c_str(), nullptr);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((from + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok = copy_tree(from + L"\\" + n, to + L"\\" + n) && ok;
        else ok = CopyFileW((from + L"\\" + n).c_str(), (to + L"\\" + n).c_str(), FALSE) && ok;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}
/* the folder named GXEE8P (any depth, case-insensitive); `other`: a game-ID-like folder for another game */
std::wstring find_game_dir(const std::wstring& p, int depth, std::wstring& other) {
    if (depth > 6) return L"";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((p + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return L"";
    std::vector<std::wstring> sub;
    std::wstring found;
    do {
        std::wstring n = fd.cFileName;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || n == L"." || n == L"..") continue;
        if (_wcsicmp(n.c_str(), L"GXEE8P") == 0) { found = p + L"\\" + n; break; }
        bool id = n.size() == 6 && (n[0] == L'G' || n[0] == L'R' || n[0] == L'S');
        for (wchar_t c : n) id = id && ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9'));
        if (id && other.empty()) other = n;
        sub.push_back(p + L"\\" + n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (!found.empty()) return found;
    for (auto& s : sub) {
        std::wstring r = find_game_dir(s, depth + 1, other);
        if (!r.empty()) return r;
    }
    return L"";
}
int count_textures(const std::wstring& p) {
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((p + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        std::wstring f = fd.cFileName;
        if (f == L"." || f == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { n += count_textures(p + L"\\" + f); continue; }
        size_t k = f.size();
        if (k > 9 && _wcsnicmp(f.c_str(), L"tex1_", 5) == 0 &&
            (_wcsicmp(f.c_str() + k - 4, L".png") == 0 || _wcsicmp(f.c_str() + k - 4, L".dds") == 0))
            n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}
void texpack_install(std::wstring src) {
    g_tp_start = GetTickCount();
    tp_say(1, "Unpacking the pack... (big packs take a minute or two)");
    bool is_folder = is_dir(src);
    /* the mod's name: the file name without extension, letters / digits / space / - _ only, at most 40 */
    std::wstring base = src.substr(src.find_last_of(L"\\/") + 1);
    if (!is_folder && base.find_last_of(L'.') != std::wstring::npos) base = base.substr(0, base.find_last_of(L'.'));
    std::string name;
    for (wchar_t c : base) {
        bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'-';
        name += ok ? (char)c : (c == L' ' || c == L'_' || c == L'.') ? ' ' : '_';
        if (name.size() >= 40) break;
    }
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty()) name = "Texture pack";
    std::wstring mods = path(L"mods");
    CreateDirectoryW(mods.c_str(), nullptr);
    std::string folder = name;
    for (int i = 2; exists(mods + L"\\" + widen(folder)); i++) folder = name + " (" + std::to_string(i) + ")";
    std::wstring dst = mods + L"\\" + widen(folder);
    std::wstring tmp = mods + L"\\.unpacking";
    rm_tree(tmp);
    std::wstring root = src;
    if (!is_folder) {
        CreateDirectoryW(tmp.c_str(), nullptr);
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        std::wstring cl = L"\"" + std::wstring(sys) + L"\\tar.exe\" -xf \"" + src + L"\" -C \"" + tmp + L"\"";
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi = {};
        DWORD code = 1;
        if (CreateProcessW(nullptr, &cl[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
        if (code != 0) {
            rm_tree(tmp);
            tp_say(3, "Couldn't unpack it. Use a .zip, .7z or .rar file (or unpack it yourself and pick the folder).");
            return;
        }
        root = tmp;
    }
    std::wstring other;
    std::wstring game = find_game_dir(root, 0, other);
    if (game.empty() && count_textures(root) > 0) game = root;  /* a folder of tex1_ files without GXEE8P */
    if (game.empty()) {
        if (!is_folder) rm_tree(tmp);
        tp_say(3, other.empty() ? "No textures found: this doesn't look like a Dolphin texture pack."
                                : "This pack is for another game (" + narrow(other) +
                                      "). Sonic Riders (USA) packs have a GXEE8P folder.");
        return;
    }
    tp_say(1, "Installing...");
    CreateDirectoryW(dst.c_str(), nullptr);
    bool ok = is_folder ? copy_tree(game, dst + L"\\textures")
                        : MoveFileExW(game.c_str(), (dst + L"\\textures").c_str(), MOVEFILE_COPY_ALLOWED) != 0;
    /* the pack's credits and licence files go along with it */
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"\\*.txt").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do CopyFileW((root + L"\\" + fd.cFileName).c_str(), (dst + L"\\" + fd.cFileName).c_str(), TRUE);
        while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!is_folder) rm_tree(tmp);
    int n = count_textures(dst + L"\\textures");
    if (!ok || n == 0) {
        rm_tree(dst);
        tp_say(3, "Couldn't copy the pack into the mods folder (disk full?).");
        return;
    }
    write_text(dst + L"\\mod.ini", "[mod]\nname=" + name + "\ngame=GXEE8P\n");
    char b[200];
    snprintf(b, sizeof b, "Installed \"%s\": %d textures, turned on. Press PLAY.", folder.c_str(), n);
    tp_say(2, b);
}

void texpack_ui(bool switch_installer) {
    note(switch_installer ? "Optional. HD texture packs made for Dolphin work on the Switch too: add the pack you downloaded "
                            "(zip, 7z, rar or a folder), then BUILD AND INSTALL (or UPDATE NOW) copies it to the SD card."
                          : "HD texture packs made for Dolphin work here. Download one, then add it: zip, 7z and rar files or a folder.");
    int tps = g_tp_state;
    ImGui::BeginDisabled(tps == 1);
    if (ImGui::Button("Add texture pack...")) {
        std::wstring f = pick_file(GetActiveWindow(),
                                   L"Texture packs (*.zip, *.7z, *.rar)\0*.zip;*.7z;*.rar\0All files (*.*)\0*.*\0",
                                   L"Pick the texture pack you downloaded");
        if (!f.empty()) { g_tp_state = 1; std::thread(texpack_install, f).detach(); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Add a pack folder...")) {
        std::wstring f = pick_folder(GetActiveWindow(), L"Pick the unpacked texture pack folder");
        if (!f.empty()) { g_tp_state = 1; std::thread(texpack_install, f).detach(); }
    }
    ImGui::EndDisabled();
    if (tps != 0) {
        std::string m;
        { std::lock_guard<std::mutex> lk(g_tp_mu); m = g_tp_msg; }
        if (tps == 1) m += "  " + std::to_string((GetTickCount() - g_tp_start) / 1000) + " s";
        ImVec4 col = tps == 3 ? ImVec4(1.0f, 0.55f, 0.45f, 1) : tps == 2 ? ImVec4(0.5f, 0.9f, 0.6f, 1) : ImVec4(1, 1, 1, 1);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::TextWrapped("%s", m.c_str());
        ImGui::PopStyleColor();
    }
    static int s_seen = 0;
    if (tps == 2 && s_seen != 2) { mods_load(); mods_save(); }  /* the new pack shows up, on, at the bottom */
    s_seen = tps;
}

/* the mods of one kind: on/off and order (up / down move past the next mod of the same kind; mods.ini keeps one list).
 * Returns how many were shown. */
int mod_list(int kind, float cw) {
    int shown = 0;
    for (int i = 0; i < (int)g_mods.size(); i++) {
        if (g_mods[i].kind != kind) continue;
        int prev = -1, next = -1;
        for (int j = i - 1; j >= 0 && prev < 0; j--) if (g_mods[j].kind == kind) prev = j;
        for (int j = i + 1; j < (int)g_mods.size() && next < 0; j++) if (g_mods[j].kind == kind) next = j;
        ImGui::PushID(i);
        bool on = g_mods[i].on;
        if (ImGui::Checkbox("##on", &on)) { g_mods[i].on = on; g_mods_dirty = true; }
        ImGui::SameLine();
        ImGui::TextUnformatted(g_mods[i].title.c_str());
        ImGui::SameLine(cw - 90);
        ImGui::BeginDisabled(prev < 0);
        if (ImGui::ArrowButton("up", ImGuiDir_Up)) { std::swap(g_mods[i], g_mods[prev]); g_mods_dirty = true; }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(next < 0);
        if (ImGui::ArrowButton("down", ImGuiDir_Down)) { std::swap(g_mods[i], g_mods[next]); g_mods_dirty = true; }
        ImGui::EndDisabled();
        ImGui::PopID();
        shown++;
    }
    return shown;
}

/* Add Silver and Blaze (user, 2026-12-22): built on this PC from the player's own Sonic Riders: Zero Gravity disc by
 * setup\add_characters.ps1 (DolphinTool reads the image, tools\zg_build_characters.py makes characters\ and gear\).
 * Nothing from that disc is shipped by us or leaves the PC. */
Child g_zg;
std::atomic<int> g_zg_state{0};  /* 0 idle, 1 working, 2 done, 3 failed */
std::mutex g_zg_mu;
std::string g_zg_msg;
DWORD g_zg_start;
std::atomic<bool> g_zg_copy{false};  /* installers: built, still to be copied to the device (zg_copy_to_device) */
void zg_sink(const std::string& line) {
    std::lock_guard<std::mutex> lk(g_zg_mu);
    if (line.compare(0, 5, "STEP ") == 0 && g_zg_state == 1) g_zg_msg = line.substr(5);
    else if (line.compare(0, 6, "ERROR ") == 0 && g_zg_state == 1) { g_zg_msg = line.substr(6); g_zg_state = 3; }
    else if (line == "DONE" && g_zg_state == 1) {
        g_zg_copy = installer();
        g_zg_msg = installer() ? "Silver, Blaze and the Gravity Stages are built. They are copied to your device next."
                               : "Silver, Blaze and the Gravity Stages are added. Press PLAY: press R in the character select for the two, and R in Track Select for the stages.";
        g_zg_state = 2;
    }
}
void zg_start(const std::wstring& src) {
    if (child_running(g_zg)) return;
    { std::lock_guard<std::mutex> lk(g_zg_mu); g_zg_msg = "Starting..."; }
    g_zg_state = 1;
    g_zg_start = GetTickCount();
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + path(L"setup\\add_characters.ps1") +
                       L"\" -Source \"" + src + L"\" -Game \"" + g_root + L"\"";
    if (installer() && !g_disc_choice.empty()) cmd += L" -Riders " + qpath(g_disc_choice);  /* only the PC setup has it in baserom\ */
    if (!start_child(g_zg, cmd, {}, true, true, zg_sink)) {
        std::lock_guard<std::mutex> lk(g_zg_mu);
        g_zg_msg = "Could not start it (PowerShell).";
        g_zg_state = 3;
    }
}
/* The installers (Switch, Android, PS5) copy what was built by running their setup once more: nothing is compiled
 * again. The SD card may have been taken out meanwhile: then it waits for it. true = nothing left to do here. */
bool zg_copy_to_device() {
    if (!g_zg_copy || g_install == INST_RUNNING || child_running(g_setup) || child_running(g_zg)) return !g_zg_copy;
    bool no_card = switch_installer() && !g_ic.sd.empty() && !exists(g_ic.sd);
    if (no_card || !installer_blocker().empty()) {
        std::lock_guard<std::mutex> lk(g_zg_mu);
        g_zg_msg = no_card ? "Silver and Blaze are built. Connect the SD card again: they are copied by themselves."
                           : "Silver and Blaze are built. Press BUILD AND INSTALL to copy them to your device.";
        return false;
    }
    g_zg_copy = false;
    g_zg_state = 0;
    g_page = P_PLAY;  /* its progress */
    start_installer();
    if (g_install == INST_RUNNING) g_status = "Copying Silver and Blaze to your device...";
    return true;
}
void zg_ui() {
    bool have = exists(path(L"characters\\Silver\\body.pack")) && exists(path(L"characters\\Blaze\\body.pack"));
    int st = g_zg_state;
    if (st == 1 && !child_running(g_zg)) {  /* it ended without a DONE or ERROR line */
        std::lock_guard<std::mutex> lk(g_zg_mu);
        if (g_zg_state == 1) { g_zg_msg = "It stopped before it was finished. Try again."; g_zg_state = 3; }
        st = g_zg_state;
    }
    note(have ? "Silver and Blaze are added (built from your own Sonic Riders: Zero Gravity). The button below also makes its 16 stages."
              : "Silver and Blaze: own Sonic Riders: Zero Gravity (Wii, North American version)? Pick your disc image and "
                "both are built from it on this PC. It takes a few minutes and needs 5 GB of free space for that time.");
    ImGui::BeginDisabled(st == 1 || (installer() && g_install == INST_RUNNING));
    if (ImGui::Button(have ? "Build Silver, Blaze and the Gravity Stages again..." : "Add Silver, Blaze and the Gravity Stages...")) {
        std::wstring f = pick_file(GetActiveWindow(),
                                   L"Wii disc images (*.iso, *.rvz, *.wbfs, *.wia, *.gcz, *.ciso)\0*.iso;*.rvz;*.wbfs;*.wia;*.gcz;*.ciso\0All files (*.*)\0*.*\0",
                                   L"Pick your Sonic Riders: Zero Gravity disc image");
        if (!f.empty()) zg_start(f);
    }
    ImGui::SameLine();
    if (ImGui::Button("Use an unpacked disc folder...")) {
        std::wstring f = pick_folder(GetActiveWindow(), L"Pick the folder Dolphin's \"Extract Entire Disc\" made");
        if (!f.empty()) zg_start(f);
    }
    ImGui::EndDisabled();
    if (st != 0) {
        std::string m;
        { std::lock_guard<std::mutex> lk(g_zg_mu); m = g_zg_msg; }
        if (st == 1) m += "  " + std::to_string((GetTickCount() - g_zg_start) / 1000) + " s";
        ImVec4 col = st == 3 ? ImVec4(1.0f, 0.55f, 0.45f, 1) : st == 2 ? ImVec4(0.5f, 0.9f, 0.6f, 1) : ImVec4(1, 1, 1, 1);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::TextWrapped("%s", m.c_str());
        ImGui::PopStyleColor();
    }
}

/* The one-time question (user, 2026-12-25). New players and players who update are asked once whether they have their
 * own Sonic Riders: Zero Gravity disc image, which Silver and Blaze are built from. "No" asks once more and says what
 * stays out of the game. The answer is kept in build\launcher\zero_gravity_asked.txt (this PC only), so the question
 * never comes back; the Mods page keeps its button. It comes up once an install has been started or done (a first-time
 * player picks the game's own disc first); a disc picked while an install or update is still running waits in that
 * file ("pending=") and its build starts when the install is done.
 * Testing: in picture and scripted runs the question stays away unless SR_LAUNCHER_ZG_ASK is set: "auto" = as for a
 * player, "1" / "2" = show the first / second question, "queued" = the message that the build comes after the install,
 * "decline" = answer No and confirm it. */
enum { ZQ_CLOSED, ZQ_ASK, ZQ_SURE, ZQ_WORKING, ZQ_QUEUED };
int g_zq = ZQ_CLOSED;
bool g_zq_asked = false;
std::wstring g_zq_pending;
void zq_save() {
    CreateDirectoryW(path(L"build").c_str(), nullptr);
    CreateDirectoryW(path(L"build\\launcher").c_str(), nullptr);
    write_text(path(L"build\\launcher\\zero_gravity_asked.txt"),
               std::string("asked=") + (g_zq_asked ? "1" : "0") + "\npending=" + narrow(g_zq_pending) + "\n");
}
void zq_load() {
    for (const std::string& l : split_lines(read_text(path(L"build\\launcher\\zero_gravity_asked.txt")))) {
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
        if (k == "asked") g_zq_asked = v == "1";
        else if (k == "pending" && !v.empty() && exists(widen(v))) g_zq_pending = widen(v);
    }
}
bool zq_have() { return exists(path(L"characters\\Silver\\body.pack")) && exists(path(L"characters\\Blaze\\body.pack")); }
/* the game's own setup has run here, so its tools (which the build needs) are on this PC */
bool zq_installed() {
    return g_mode == M_LAUNCHER ? g_ready.built : exists(path(L"build\\launcher\\last_install.txt")) && g_install != INST_FAILED;
}
/* the installers have no Mods page: "Silver & Blaze" in the menu on the left (the maintainer could not find a way to try
 * again, 2026-12-26), and the same button on the Install page when an install is done */
void page_installer_zg() {
    section("SILVER AND BLAZE");
    if (!zq_installed()) {
        ImGui::TextWrapped("Install the game first (the Install page). After that you can add Silver the Hedgehog and Blaze the Cat here.");
        return;
    }
    zg_ui();
    ImGui::Spacing();
    note("When they are built they are copied to your device by themselves. You can do this as often as you like.");
}
void installer_zg() {
    if (!installer() || !zq_installed()) return;
    ImGui::Spacing();
    section("SILVER AND BLAZE (OPTIONAL)");
    zg_ui();
}
void zq_take(const std::wstring& src, bool busy) {
    if (src.empty()) return;  /* the file window was closed: the question stays */
    g_zq_asked = true;
    if (!busy && zq_installed()) {
        g_zq_pending.clear();
        zg_start(src);
        g_zq = ZQ_WORKING;
    } else {
        g_zq_pending = src;
        g_zq = ZQ_QUEUED;
    }
    zq_save();
}
void zq_frame() {
    static int inited = 0;
    static const char* test = nullptr;
    if (!inited) {
        inited = 1;
        zq_load();
        test = getenv("SR_LAUNCHER_ZG_ASK");
        bool scripted = getenv("SR_LAUNCHER_SHOT") || getenv("SR_LAUNCHER_TEST") || getenv("SR_LAUNCHER_INSTALL") ||
                        getenv("SR_LAUNCHER_UPDATE_TEST") || getenv("SR_LAUNCHER_ZG");
        if (scripted && !test) inited = 2;  /* 2 = never ask in this run */
        if (test && !strcmp(test, "1")) g_zq = ZQ_ASK;
        if (test && !strcmp(test, "2")) g_zq = ZQ_SURE;
        if (test && !strcmp(test, "queued")) g_zq = ZQ_QUEUED;  /* the "built right after the install" message is open */
        if (test && !strcmp(test, "decline")) { g_zq_asked = true; g_zq_pending.clear(); zq_save(); }
    }
    bool busy = g_install == INST_RUNNING || child_running(g_setup) || child_running(g_game) || child_running(g_zg);
    /* the disc picked earlier: its turn. The "built right after the install" message may still be open: it says nothing
     * has to be done, but until 2026-12-27 the build waited for its OK, and a player who left it open got no Silver and Blaze */
    if (!g_zq_pending.empty() && !busy && zq_installed()) {
        std::wstring src = g_zq_pending;
        g_zq_pending.clear();
        zq_save();
        zg_start(src);
        g_zq = ZQ_WORKING;
    }
    if (g_zg_copy) zg_copy_to_device();
    if (inited != 2 && g_zq == ZQ_CLOSED && !g_zq_asked && !zq_have() && g_zg_state == 0 &&
        (zq_installed() || g_install == INST_RUNNING))
        g_zq = ZQ_ASK;
    if (g_zq == ZQ_CLOSED) return;
    const char* title = "Silver and Blaze##zq";
    if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
    ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(centre, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(600 * g_dpi, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22 * g_dpi, 18 * g_dpi));
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                    ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PopStyleVar();
        return;
    }
    ImVec2 half((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f, 40 * g_dpi);
    if (g_zq == ZQ_ASK) {
        section("NEW: SILVER AND BLAZE");
        ImGui::Spacing();
        ImGui::TextWrapped("Silver the Hedgehog and Blaze the Cat can race in this version, with their own boards "
                           "(Psychic Wave and Flame Lance) and Blaze's Running Gear.");
        ImGui::Spacing();
        ImGui::TextWrapped("They are built on this PC from your own copy of Sonic Riders: Zero Gravity "
                           "(Wii, North American version). Do you have its disc image?");
        ImGui::Spacing();
        note("It takes a few minutes and needs about 5 GB of free space while it works. Your disc image is only read, "
             "never changed, and nothing from it leaves this PC.");
        ImGui::Spacing();
        ImGui::Spacing();
        if (big_button("Yes, pick my disc image...", half, true, true))
            zq_take(pick_file(GetActiveWindow(),
                              L"Wii disc images (*.iso, *.rvz, *.wbfs, *.wia, *.gcz, *.ciso)\0*.iso;*.rvz;*.wbfs;*.wia;*.gcz;*.ciso\0All files (*.*)\0*.*\0",
                              L"Pick your Sonic Riders: Zero Gravity disc image"), busy);
        ImGui::SameLine();
        if (big_button("No, I don't have it", half, false, true)) g_zq = ZQ_SURE;
        ImGui::Spacing();
        if (ImGui::SmallButton("My disc is an unpacked folder..."))
            zq_take(pick_folder(GetActiveWindow(), L"Pick the folder Dolphin's \"Extract Entire Disc\" made"), busy);
        ImGui::SameLine();
        note("You are asked only this once.");
    } else if (g_zq == ZQ_SURE) {
        section("ARE YOU SURE?");
        ImGui::Spacing();
        ImGui::TextWrapped("Without Sonic Riders: Zero Gravity these stay out of the game:");
        ImGui::Spacing();
        ImGui::BulletText("Silver the Hedgehog and Blaze the Cat");
        ImGui::BulletText("their boards, Psychic Wave and Flame Lance");
        ImGui::BulletText("Blaze's Running Gear");
        ImGui::Spacing();
        ImGui::TextWrapped("Everything else in the game works the same, online too.");
        ImGui::Spacing();
        note(installer() ? "This question will not come back. You can still add them any time: start this installer again and "
                           "pick \"Silver & Blaze\" on the left."
                         : "This question will not come back. You can still add them any time: open the Mods page and press "
                           "\"Add Silver, Blaze and the Gravity Stages...\".");
        ImGui::Spacing();
        ImGui::Spacing();
        if (big_button("Go back", half, true, true)) g_zq = ZQ_ASK;
        ImGui::SameLine();
        if (big_button("Continue without them", half, false, true)) {
            g_zq_asked = true;
            g_zq_pending.clear();
            zq_save();
            g_zq = ZQ_CLOSED;
            ImGui::CloseCurrentPopup();
        }
    } else if (g_zq == ZQ_QUEUED) {
        section("GOT IT");
        ImGui::Spacing();
        ImGui::TextWrapped("Silver and Blaze are built right after the install that is running now. You don't have to do anything: "
                           "it starts by itself and takes a few minutes more.");
        ImGui::Spacing();
        ImGui::Spacing();
        if (big_button("OK", half, true, true)) { g_zq = ZQ_CLOSED; ImGui::CloseCurrentPopup(); }
    } else {  /* ZQ_WORKING: the build's own lines, then its result */
        int st = g_zg_state;
        if (st == 1 && !child_running(g_zg)) {  /* it ended without a DONE or ERROR line */
            std::lock_guard<std::mutex> lk(g_zg_mu);
            if (g_zg_state == 1) { g_zg_msg = "It stopped before it was finished. Try again."; g_zg_state = 3; }
            st = g_zg_state;
        }
        section(st == 2 ? "DONE" : st == 3 ? "IT DID NOT WORK" : "BUILDING SILVER AND BLAZE");
        ImGui::Spacing();
        std::string m;
        { std::lock_guard<std::mutex> lk(g_zg_mu); m = g_zg_msg; }
        if (st == 1) m += "  " + std::to_string((GetTickCount() - g_zg_start) / 1000) + " s";
        ImGui::PushStyleColor(ImGuiCol_Text, st == 3 ? ImVec4(1.0f, 0.55f, 0.45f, 1) : st == 2 ? ImVec4(0.5f, 0.9f, 0.6f, 1) : ImVec4(1, 1, 1, 1));
        ImGui::TextWrapped("%s", m.c_str());
        ImGui::PopStyleColor();
        ImGui::Spacing();
        if (st == 1) note(installer() ? "Keep this program open: the work goes on. You can hide this message."
                                      : "You can keep this window open or hide it: the work goes on, and the Mods page shows it too.");
        if (st == 3) note(installer() ? "The game itself is installed. You can also try again later: pick "
                                        "\"Silver & Blaze\" on the left."
                                      : "You can also try again later: open the Mods page and press \"Add Silver, Blaze and the Gravity Stages...\".");
        ImGui::Spacing();
        ImGui::Spacing();
        if (st == 3) {
            if (big_button("Try again...", half, true, true)) { g_zg_state = 0; g_zq = ZQ_ASK; }
            ImGui::SameLine();
        }
        if (big_button(st == 1 ? "Hide" : st == 3 ? "Close" : "OK", half, st != 3, true)) { g_zq = ZQ_CLOSED; ImGui::CloseCurrentPopup(); }
        if (st == 0) { g_zq = ZQ_CLOSED; ImGui::CloseCurrentPopup(); }  /* the copy has started: the page shows it */
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

/* Mods sorted by kind (user, 2026-12-12: one list mixing texture packs, songs and gear was a jumble). The kind comes
 * from what each mod folder holds (mod_kind); song packs are on the Custom Music page. */
void page_mods(float w) {
    float cw = std::min(w, 620.0f);
    section("TEXTURES");
    texpack_ui(false);
    ImGui::Spacing();
    if (mod_list(MK_TEXTURES, cw) > 1) note("When two packs change the same texture, the lower one wins.");
    ImGui::Spacing();
    section("CHARACTERS AND GEAR");
    if (!mod_list(MK_GEAR, cw)) note("None yet. Character models, Extreme Gear models and gear stats show up here.");
    ImGui::Spacing();
    zg_ui();
    ImGui::Spacing();
    section("STAGES");
    if (!mod_list(MK_STAGES, cw)) note("None yet. Mods that change the stages show up here.");
    bool other = false;
    for (const Mod& m : g_mods) other |= m.kind == MK_OTHER;
    if (other) {
        ImGui::Spacing();
        section("OTHER");
        mod_list(MK_OTHER, cw);
    }
    ImGui::Spacing();
    note("Song packs are on the Custom Music page. Each mod sits in its own folder inside mods\\ (docs\\MODDING.md); "
         "changes apply the next time the game starts.");
    if (ImGui::Button("Open the mods folder")) {
        CreateDirectoryW(path(L"mods").c_str(), nullptr);
        open_in_explorer(path(L"mods"));
    }
    ImGui::SameLine();
    if (ImGui::Button("Look again")) mods_load();
}

/* ---------------------------------------------------------------- Custom Music: mods\<pack>\music\<stage or menu>\,
 * saves\music.ini. The same rules as the game (runtime/src/music.c): the songs of every mod that is on, in mods.ini
 * order, each folder sorted by name; a pack's music.ini sets defaults, the player's saves\music.ini (written here and
 * by the in-game Music page) wins. Shuffle on: each song (and the game's own) plays as often as its weight, never
 * twice in a row; off: the one song chosen ("play = "). Changes apply the next time that music starts.
 * The page is drawn by hand to match the design the user approved (three columns: stages and menus, the chosen one's
 * songs, "What plays next"). Songs added here are copied into mods\My Music and converted in the background with the
 * game's own converter (runtime/src/music_convert.c, built into the launcher). */
extern "C" {
int music_convert(const char* src, const char* dst);
int16_t* music_decode_pcm(const char* src, unsigned* channels, unsigned* rate, uint64_t* frames);
void rt_log(const char*, ...) {}
uint64_t platform_now_ns(void) { return GetTickCount64() * 1000000ull; }
}

/* The page's design is 1040 units wide; one unit is at least kMusicScale pixels (times the screen's scaling), and the
 * launcher window cannot be made narrower than that plus the sidebar (kMusicWindowW, WM_GETMINMAXINFO). */
constexpr float kMusicScale = 1.2f;
constexpr int kMusicWindowW = 1520;  /* 220 sidebar + 1 + 2 x 16 margin + 1040 x 1.2, + the window frame */
struct MusCat { const char* name; const char* tile; ImU32 c1, c2; bool menu; };
#define MC(a, b) IM_COL32(((a) >> 16) & 255, ((a) >> 8) & 255, (a) & 255, 255), IM_COL32(((b) >> 16) & 255, ((b) >> 8) & 255, (b) & 255, 255)
constexpr int kNStages = 16, kNCats = 19;
const MusCat kCats[kNCats] = {
    {"Metal City", "MC", MC(0x1E6BD6, 0x7A3CF0), false},        {"Splash Canyon", "SC", MC(0x11A3A3, 0x3B82F6), false},
    {"Egg Factory", "EF", MC(0xD24B2A, 0x7C2D12), false},       {"Green Cave", "GC", MC(0x1F9D55, 0x14532D), false},
    {"Sand Ruins", "SR", MC(0xD99A2B, 0x9A3412), false},        {"Babylon Garden", "BG", MC(0x3BA776, 0xC7A33A), false},
    {"Digital Dimension", "DD", MC(0x13B5C8, 0x1D2B8F), false}, {"Sega Carnival", "SC", MC(0xE2468E, 0xF59E0B), false},
    {"Night Chase", "NC", MC(0x3B3FB6, 0x0F172A), false},       {"Red Canyon", "RC", MC(0xC2410C, 0x7F1D1D), false},
    {"Ice Factory", "IF", MC(0x5BB5E8, 0x1E3A8A), false},       {"White Cave", "WC", MC(0x9FB3C8, 0x334155), false},
    {"Dark Desert", "DD", MC(0x8B5E34, 0x1C1917), false},       {"Sky Road", "SR", MC(0x38BDF8, 0xE0F2FE), false},
    {"Babylon Guardian", "BG", MC(0xB88A2A, 0x3F3A12), false},  {"Sega Illusion", "SI", MC(0xA855F7, 0xEC4899), false},
    {"Title screen", "TS", MC(0x64748B, 0x1E293B), true},       {"Main menu", "MM", MC(0xE3A82B, 0x7C4A03), true},
    {"Results", "RS", MC(0x22C55E, 0x14532D), true}};
#undef MC
const char* const kWeights[4] = {"off", "rare", "normal", "often"};
/* state: 0 ready to play in the game, 1 being converted, 2 could not be converted here (the game tries again) */
struct MusicSong { std::string pack, pack_title, file, key, title; std::wstring full, adx; int w = 2, len = -1, state = 0; };
struct MusicStage { std::vector<MusicSong> songs; bool shuffle = true; int orig = 1, fixed = 0; };
MusicStage g_mus[kNCats];
int g_mus_sel;
bool g_mus_loaded;
std::string g_mus_msg;
std::vector<std::wstring> g_mus_dropped;  /* files dropped on the window (WM_DROPFILES) */
std::vector<std::string> g_mus_races;     /* "Try 5 races": the songs of five sample races */
char g_mus_find[64];

MusicStage music_default(int cat) {
    MusicStage m;
    m.shuffle = !kCats[cat].menu;
    m.orig = kCats[cat].menu ? 2 : 1;
    return m;
}
std::string music_letters(const std::string& s) {
    std::string out;
    for (char c : s) if (isalpha((unsigned char)c)) out += (char)tolower((unsigned char)c);
    return out;
}
int music_cat_of(const std::string& dir) {  /* "01 Metal City", "1", "metal-city", "Main menu" -> 0-18, else -1 */
    size_t p = dir.find_first_of("0123456789");
    if (p != std::string::npos) {
        int v = atoi(dir.c_str() + p);
        if (v >= 1 && v <= kNStages) return v - 1;
    }
    std::string have = music_letters(dir);
    for (int s = 0; s < kNCats; s++)
        if (have.find(music_letters(kCats[s].name)) != std::string::npos) return s;
    return -1;
}
int music_weight_word(std::string v) {
    for (char& c : v) c = (char)tolower((unsigned char)c);
    if (!v.compare(0, 6, "normal") || !v.compare(0, 2, "on") || !v.compare(0, 3, "yes")) return 2;
    if (!v.compare(0, 3, "off") || !v.compare(0, 2, "no") || (!v.empty() && v[0] == '0')) return 0;
    if (!v.compare(0, 4, "rare") || (!v.empty() && v[0] == '1')) return 1;
    if (!v.compare(0, 5, "often") || (!v.empty() && v[0] == '3')) return 3;
    return 2;
}
std::string music_ext(const std::string& f) {
    size_t dot = f.find_last_of('.');
    std::string e = dot == std::string::npos ? "" : f.substr(dot);
    for (char& c : e) c = (char)tolower((unsigned char)c);
    return e;
}
bool music_ext_ok(const std::string& f) {
    std::string e = music_ext(f);
    return e == ".adx" || e == ".mp3" || e == ".ogg" || e == ".flac" || e == ".wav";
}
/* "my_cool_song.mp3" -> "my cool song", "Last-Lap-Lights.wav" -> "Last Lap Lights"; a name that already has spaces
 * keeps its hyphens ("Un-Gravitify (Remix)") (as music.c title_of) */
std::string music_title(const std::string& file) {
    std::string t = file;
    size_t dot = t.find_last_of('.');
    if (dot != std::string::npos && dot) t.erase(dot);
    const bool spaced = t.find(' ') != std::string::npos;
    for (size_t i = 0; i < t.size(); i++)
        if (t[i] == '_' || (t[i] == '-' && !spaced)) t[i] = ' ';
    return t;
}
std::vector<std::pair<std::string, bool>> list_dir(const std::wstring& dir) {  /* (name, is a folder) */
    std::vector<std::pair<std::string, bool>> v;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return v;
    do {
        if (fd.cFileName[0] == L'.') continue;
        bool d = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (!d && fd.nFileSizeHigh == 0 && fd.nFileSizeLow < 0x40) continue;
        v.push_back({narrow(fd.cFileName), d});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return v;
}
uint64_t file_size(const std::wstring& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
}
int adx_seconds(const std::wstring& p) {  /* the length in an ADX header: samples / rate */
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return -1;
    unsigned char h[16];
    size_t n = fread(h, 1, 16, f);
    fclose(f);
    if (n < 16 || h[0] != 0x80) return -1;
    uint32_t rate = (uint32_t)h[8] << 24 | h[9] << 16 | h[10] << 8 | h[11], samples = (uint32_t)h[12] << 24 | h[13] << 16 | h[14] << 8 | h[15];
    return rate ? (int)(samples / rate) : -1;
}
/* a path the C library's fopen can open (the converter): the system code page, else the folder's short name */
bool music_cpath(const std::wstring& w, std::string& out) {
    auto acp = [](const std::wstring& s, std::string& o) {
        BOOL lossy = FALSE;
        char buf[1024];
        int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, s.c_str(), -1, buf, sizeof buf, nullptr, &lossy);
        if (n <= 0 || lossy) return false;
        o = buf;
        return true;
    };
    std::wstring rel = w;
    if (rel.compare(0, g_root.size() + 1, g_root + L"\\") == 0) rel = rel.substr(g_root.size() + 1);  /* the launcher runs in g_root */
    if (acp(rel, out)) return true;
    size_t cut = w.find_last_of(L'\\');
    wchar_t sh[MAX_PATH];
    if (cut == std::wstring::npos || !GetShortPathNameW(w.substr(0, cut).c_str(), sh, MAX_PATH)) return false;
    return acp(std::wstring(sh) + w.substr(cut), out);
}

/* ---- background conversion (one worker; results picked up by the page) ---- */
struct MusicJob { std::wstring src, dst; };
std::mutex g_conv_mu;
std::vector<MusicJob> g_conv_jobs;
std::map<std::wstring, int> g_conv_done;  /* dst -> 1 converted, -1 failed */
bool g_conv_running;
void make_dirs(const std::wstring& d) {  /* every missing folder of d */
    for (size_t i = d.find(L'\\', 3); i != std::wstring::npos; i = d.find(L'\\', i + 1))
        CreateDirectoryW(d.substr(0, i).c_str(), nullptr);
    CreateDirectoryW(d.c_str(), nullptr);
}
void music_convert_worker() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        MusicJob j;
        {
            std::lock_guard<std::mutex> lk(g_conv_mu);
            if (g_conv_jobs.empty()) { g_conv_running = false; return; }
            j = g_conv_jobs.front();
            g_conv_jobs.erase(g_conv_jobs.begin());
        }
        int ok = -1;
        std::string s, d;
        make_dirs(j.dst.substr(0, j.dst.find_last_of(L'\\')));
        std::wstring tmp = j.dst + L".part";  /* a half-written file is never taken for a finished one */
        if (music_cpath(j.src, s) && music_cpath(tmp, d) && music_convert(s.c_str(), d.c_str()) &&
            MoveFileExW(tmp.c_str(), j.dst.c_str(), MOVEFILE_REPLACE_EXISTING))
            ok = 1;
        else
            DeleteFileW(tmp.c_str());
        std::lock_guard<std::mutex> lk(g_conv_mu);
        g_conv_done[j.dst] = ok;
    }
}
void music_convert_queue(const std::wstring& src, const std::wstring& dst) {
    std::lock_guard<std::mutex> lk(g_conv_mu);
    if (g_conv_done.count(dst)) return;
    for (const MusicJob& j : g_conv_jobs) if (j.dst == dst) return;
    g_conv_done[dst] = 0;
    g_conv_jobs.push_back({src, dst});
    if (!g_conv_running) {
        g_conv_running = true;
        std::thread(music_convert_worker).detach();
    }
}

void music_load() {
    for (int c = 0; c < kNCats; c++) g_mus[c] = music_default(c);
    for (const Mod& mod : g_mods) {
        if (!mod.on) continue;
        std::wstring base = path(L"mods\\") + widen(mod.folder) + L"\\music";
        for (const auto& sub : list_dir(base)) {
            int ci = sub.second ? music_cat_of(sub.first) : -1;
            if (ci < 0) continue;
            MusicStage& m = g_mus[ci];
            std::wstring dir = base + L"\\" + widen(sub.first);
            size_t first = m.songs.size();
            for (const auto& f : list_dir(dir)) {
                if (f.second || !music_ext_ok(f.first)) continue;
                MusicSong g;
                g.pack = mod.folder, g.pack_title = mod.title, g.file = f.first, g.key = mod.folder + "/" + f.first;
                g.title = music_title(f.first);
                g.full = dir + L"\\" + widen(f.first);
                if (music_ext(f.first) == ".adx") g.adx = g.full;
                else {  /* the converted copy, named as music.c names it */
                    g.adx = dir + L"\\.converted\\" + widen(f.first) + L"." + std::to_wstring(file_size(g.full)) + L".adx";
                    DeleteFileW(g.adx.c_str());  /* a copy from before the loop fix (stops after one pass) */
                    g.adx = dir + L"\\.converted\\" + widen(f.first) + L"." + std::to_wstring(file_size(g.full)) + L".v2.adx";
                    if (file_size(g.adx) <= 0x400) {
                        g.state = 1;
                        music_convert_queue(g.full, g.adx);
                    }
                }
                if (!g.state) g.len = adx_seconds(g.adx);
                m.songs.push_back(g);
            }
            std::sort(m.songs.begin() + first, m.songs.end(), [](const MusicSong& a, const MusicSong& b) { return a.file < b.file; });
            for (const std::string& l : split_lines(read_text(dir + L"\\music.ini"))) {  /* the pack's defaults */
                size_t eq = l.find('=');
                if (eq == std::string::npos || l[0] == '#' || l[0] == ';' || l[0] == '[') continue;
                std::string k = l.substr(0, eq), v = l.substr(eq + 1);
                while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
                while (!k.empty() && (k[0] == ' ' || k[0] == '\t')) k.erase(0, 1);
                while (!v.empty() && (v[0] == ' ' || v[0] == '\t')) v.erase(0, 1);
                if (k == "shuffle") m.shuffle = music_weight_word(v) != 0;
                else if (k == "original") m.orig = music_weight_word(v);
                else if (k == "play") {
                    if (v == "original") m.fixed = -1;
                    for (size_t i = first; i < m.songs.size(); i++) if (m.songs[i].file == v) m.fixed = (int)i;
                } else
                    for (size_t i = first; i < m.songs.size(); i++)
                        if (m.songs[i].file == k) m.songs[i].w = music_weight_word(v);
            }
        }
    }
    MusicStage* cur = nullptr;  /* the player's choices */
    for (const std::string& l : split_lines(read_text(path(L"saves\\music.ini")))) {
        if (!l.empty() && l[0] == '[') {
            size_t e = l.find(']');
            int ci = music_cat_of(l.substr(1, e == std::string::npos ? std::string::npos : e - 1));
            cur = ci >= 0 ? &g_mus[ci] : nullptr;
            continue;
        }
        size_t eq = l.find(" = ");
        if (!cur || eq == std::string::npos) continue;
        std::string k = l.substr(0, eq), v = l.substr(eq + 3);
        if (k == "shuffle") cur->shuffle = music_weight_word(v) != 0;
        else if (k == "original") cur->orig = music_weight_word(v);
        else if (k == "play") {
            if (v == "original") cur->fixed = -1;
            for (size_t i = 0; i < cur->songs.size(); i++) if (cur->songs[i].key == v) cur->fixed = (int)i;
        } else
            for (MusicSong& s : cur->songs)
                if (s.key == k) s.w = music_weight_word(v);
    }
    for (MusicStage& m : g_mus) if (m.fixed >= (int)m.songs.size()) m.fixed = m.songs.empty() ? -1 : 0;
    g_mus_loaded = true;
}
void music_save() {  /* the format of music.c user_save */
    std::string s = "# Your music choices (the Music page). Songs live in mods/<pack>/music/<stage or menu>/.\n";
    for (int i = 0; i < kNCats; i++) {
        const MusicStage& m = g_mus[i];
        const MusicStage d = music_default(i);
        if (m.songs.empty() && m.shuffle == d.shuffle && m.orig == d.orig) continue;
        s += std::string("\n[") + kCats[i].name + "]\nshuffle = " + (m.shuffle ? "on" : "off") + "\noriginal = " + kWeights[m.orig & 3] +
             "\nplay = " + (m.fixed >= 0 && m.fixed < (int)m.songs.size() ? m.songs[m.fixed].key : std::string("original")) + "\n";
        for (const MusicSong& g : m.songs) s += g.key + " = " + kWeights[g.w & 3] + "\n";
    }
    CreateDirectoryW(path(L"saves").c_str(), nullptr);
    if (!write_text(path(L"saves\\music.ini"), s)) g_mus_msg = "Could not write saves\\music.ini.";
}
std::wstring music_my_dir(int cat) {  /* mods\My Music\music\01 Metal City, ...\Main menu */
    char n[64];
    if (kCats[cat].menu) snprintf(n, sizeof n, "%s", kCats[cat].name);
    else snprintf(n, sizeof n, "%02d %s", cat + 1, kCats[cat].name);
    return path(L"mods\\My Music\\music\\") + widen(n);
}

/* what the game does for one race: `last` is the entry of the race before (-1 none); entry 0 = the original */
int music_weight(const MusicStage& m, int e) { return e == 0 ? m.orig : m.songs[e - 1].w; }
int music_sim_pick(const MusicStage& m, int last) {
    int n = (int)m.songs.size() + 1;
    if (!m.shuffle) return m.fixed + 1;
    int alive = 0;
    for (int e = 0; e < n; e++) alive += music_weight(m, e) > 0;
    for (int pass = 0; pass < 2; pass++) {
        int tot = 0;
        for (int e = 0; e < n; e++) tot += (pass == 0 && alive > 1 && e == last) ? 0 : music_weight(m, e);
        if (!tot) continue;
        int r = rand() % tot;
        for (int e = 0; e < n; e++) {
            int w = (pass == 0 && alive > 1 && e == last) ? 0 : music_weight(m, e);
            if (r < w) return e;
            r -= w;
        }
    }
    return 0;
}
/* each entry's share of the races, 0-1 (the formula of music.c music_chance: no song plays twice in a row) */
std::vector<float> music_chances(const MusicStage& m) {
    int n = (int)m.songs.size() + 1;
    std::vector<float> p(n, 0.0f);
    if (!m.shuffle) { p[m.fixed + 1] = 1; return p; }
    int tot = 0, alive = 0;
    for (int e = 0; e < n; e++) { tot += music_weight(m, e); alive += music_weight(m, e) > 0; }
    if (!tot) { p[0] = 1; return p; }
    float sum = 0;
    for (int e = 0; e < n; e++) {
        int w = music_weight(m, e);
        p[e] = alive < 2 ? (w ? 1.0f : 0.0f) : (float)(w * (tot - w));
        sum += p[e];
    }
    for (float& x : p) x /= sum;
    return p;
}
void music_try_races() {
    const MusicStage& m = g_mus[g_mus_sel];
    g_mus_races.clear();
    int last = -1;
    for (int r = 0; r < 5; r++) {
        last = music_sim_pick(m, last);
        g_mus_races.push_back(last == 0 ? "Original game song" : m.songs[last - 1].title);
    }
}
/* SR_LAUNCHER_MUSIC_SIM=<category 1-19>:<races> (testing): shares of that many simulated races against the chances
 * the page shows, written to <SR_LAUNCHER_SHOT>.sim.txt */
std::string music_sim_report(int cat, int races) {
    const MusicStage& m = g_mus[cat];
    std::vector<float> p = music_chances(m);
    std::vector<int> count(p.size(), 0);
    int last = -1, repeats = 0;
    for (int r = 0; r < races; r++) {
        int e = music_sim_pick(m, last);
        repeats += e == last;
        last = e;
        count[e]++;
    }
    char t[300];
    snprintf(t, sizeof t, "%s: %d races, %d repeats\n", kCats[cat].name, races, repeats);
    std::string out = t;
    for (size_t e = 0; e < p.size(); e++) {
        snprintf(t, sizeof t, "  %s: shown %.0f%%, simulated %.1f%%\n", e ? m.songs[e - 1].file.c_str() : "original", p[e] * 100, 100.0 * count[e] / races);
        out += t;
    }
    return out;
}

void music_refresh_mods() {  /* a new mod folder (My Music) shows up, on, at the bottom */
    bool known = false;
    for (const Mod& m : g_mods) known |= m.folder == "My Music";
    if (!known) {
        if (g_mods_dirty) mods_save();
        mods_load();
        mods_save();
    }
}
void music_add(const std::vector<std::wstring>& files, int cat) {
    std::wstring dir = music_my_dir(cat);
    make_dirs(dir);
    int added = 0, skipped = 0, there = 0;
    std::string first_key;
    for (const std::wstring& f : files) {
        std::wstring name = f.substr(f.find_last_of(L"\\/") + 1);
        if (!music_ext_ok(narrow(name))) { skipped++; continue; }
        for (wchar_t& ch : name)  /* the game opens files by plain names: other letters become "_" */
            if (ch > 126 || ch < 32) ch = L'_';
        if (exists(dir + L"\\" + name)) { there++; continue; }
        if (!CopyFileW(f.c_str(), (dir + L"\\" + name).c_str(), TRUE)) { skipped++; continue; }
        if (first_key.empty()) first_key = "My Music/" + narrow(name);
        added++;
    }
    bool was_empty = g_mus[cat].songs.empty();
    music_refresh_mods();
    for (Mod& m : g_mods)
        if (m.folder == "My Music" && !m.on && added) { m.on = true; mods_save(); }  /* adding songs turns the pack back on */
    music_load();
    MusicStage& m = g_mus[cat];
    if (was_empty && added && !m.shuffle)  /* a menu's first song: play it (not the original) */
        for (size_t i = 0; i < m.songs.size(); i++) if (m.songs[i].key == first_key) m.fixed = (int)i;
    music_save();
    char t[260];
    if (added) snprintf(t, sizeof t, "%d song%s added to %s.", added, added == 1 ? "" : "s", kCats[cat].name);
    else snprintf(t, sizeof t, "No songs added.");
    g_mus_msg = t;
    if (there) g_mus_msg += there == 1 ? " One was already there." : " Some were already there.";
    if (skipped) g_mus_msg += " Some files were skipped: only MP3, OGG, FLAC, WAV and ADX songs work.";
    music_try_races();
}
void music_remove(int cat, int i) {  /* a song of My Music: its file and its converted copy */
    MusicSong g = g_mus[cat].songs[i];
    DeleteFileW(g.full.c_str());
    if (g.adx != g.full) DeleteFileW(g.adx.c_str());
    music_load();
    music_save();
    g_mus_msg = "Removed " + g.title + " from " + kCats[cat].name + ".";
    music_try_races();
}
std::vector<std::wstring> pick_songs(HWND owner) {
    std::vector<wchar_t> buf(64 * 1024, 0);
    OPENFILENAMEW ofn = {sizeof ofn};
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Songs (*.mp3;*.ogg;*.flac;*.wav;*.adx)\0*.mp3;*.ogg;*.flac;*.wav;*.adx\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = (DWORD)buf.size();
    ofn.lpstrTitle = L"Add songs";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    std::vector<std::wstring> out;
    if (!GetOpenFileNameW(&ofn)) return out;
    std::wstring dir = buf.data();
    const wchar_t* p = buf.data() + dir.size() + 1;
    if (!*p) { out.push_back(dir); return out; }  /* one file: its whole path */
    for (; *p; p += wcslen(p) + 1) out.push_back(dir + L"\\" + p);
    return out;
}

/* ---- preview: the song decoded on a thread, played through waveOut ---- */
std::vector<int16_t> adx_decode(const std::wstring& p, unsigned* ch, unsigned* rate) {  /* CRI ADX, 4-bit ADPCM */
    std::vector<int16_t> out;
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return out;
    std::vector<unsigned char> d;
    unsigned char buf[65536];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) d.insert(d.end(), buf, buf + n);
    fclose(f);
    if (d.size() < 0x20 || d[0] != 0x80 || d[5] != 18 || d[6] != 4 || !d[7] || d[7] > 2) return out;
    size_t at = ((size_t)d[2] << 8 | d[3]) + 4;
    *ch = d[7];
    *rate = (uint32_t)d[8] << 24 | d[9] << 16 | d[10] << 8 | d[11];
    uint32_t samples = (uint32_t)d[12] << 24 | d[13] << 16 | d[14] << 8 | d[15];
    double hp = (double)(d[16] << 8 | d[17]), z = cos(2.0 * 3.14159265358979 * hp / *rate), a = 1.41421356237 - z, b = 1.41421356237 - 1.0;
    double c = (a - sqrt((a + b) * (a - b))) / b;
    int c1 = (int)floor(c * 8192.0), c2 = (int)floor(c * c * -4096.0), h1[2] = {0, 0}, h2[2] = {0, 0};
    if (!*rate || samples > 48000u * 60 * 20) return out;
    out.resize((size_t)samples * *ch);
    for (uint32_t s = 0; s < samples; s += 32) {
        for (unsigned k = 0; k < *ch; k++, at += 18) {
            if (at + 18 > d.size()) return out;
            int scale = ((d[at] << 8 | d[at + 1]) & 0x1FFF) + 1;
            for (int i = 0; i < 32 && s + i < samples; i++) {
                int nib = (d[at + 2 + i / 2] >> (i & 1 ? 0 : 4)) & 15;
                if (nib & 8) nib -= 16;
                int v = nib * scale + ((c1 * h1[k] + c2 * h2[k]) >> 12);
                v = std::clamp(v, -32768, 32767);
                h2[k] = h1[k], h1[k] = v;
                out[(size_t)(s + i) * *ch + k] = (int16_t)v;
            }
        }
    }
    return out;
}
struct MusicPreview {
    std::string key;            /* "<category>:<song key>" playing or being decoded, empty none */
    std::atomic<int> ready{0};  /* 1 decoded, -1 failed */
    std::vector<int16_t> pcm;
    unsigned ch = 0, rate = 0;
    int gen = 0;
    HWAVEOUT out = nullptr;
    WAVEHDR hdr = {};
    bool playing = false;
} g_prev;
std::mutex g_prev_mu;
void preview_stop() {
    if (g_prev.out) {
        waveOutReset(g_prev.out);
        waveOutUnprepareHeader(g_prev.out, &g_prev.hdr, sizeof g_prev.hdr);
        waveOutClose(g_prev.out);
        g_prev.out = nullptr;
    }
    std::lock_guard<std::mutex> lk(g_prev_mu);
    g_prev.gen++;
    g_prev.playing = false;
    g_prev.key.clear();
    g_prev.ready = 0;
}
void preview_start(const std::string& key, const MusicSong& g) {
    preview_stop();
    int gen;
    {
        std::lock_guard<std::mutex> lk(g_prev_mu);
        g_prev.key = key;
        gen = g_prev.gen;
    }
    std::wstring src = g.full;
    std::thread([src, gen] {
        std::vector<int16_t> pcm;
        unsigned ch = 0, rate = 0;
        if (music_ext(narrow(src)) == ".adx") pcm = adx_decode(src, &ch, &rate);
        else {
            std::string c;
            uint64_t frames = 0;
            int16_t* p = music_cpath(src, c) ? music_decode_pcm(c.c_str(), &ch, &rate, &frames) : nullptr;
            if (p) { pcm.assign(p, p + frames * ch); free(p); }
        }
        std::lock_guard<std::mutex> lk(g_prev_mu);
        if (gen != g_prev.gen) return;  /* stopped or another song chosen meanwhile */
        g_prev.pcm.swap(pcm);
        g_prev.ch = ch, g_prev.rate = rate;
        g_prev.ready = g_prev.pcm.empty() ? -1 : 1;
    }).detach();
}
void preview_poll() {
    if (g_prev.playing && (g_prev.hdr.dwFlags & WHDR_DONE)) preview_stop();  /* the song ended */
    if (g_prev.key.empty() || g_prev.playing) return;
    int r = g_prev.ready;
    if (r < 0) { preview_stop(); g_mus_msg = "This song could not be played here."; return; }
    if (r == 0) return;
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_PCM, wf.nChannels = (WORD)g_prev.ch, wf.nSamplesPerSec = g_prev.rate, wf.wBitsPerSample = 16;
    wf.nBlockAlign = (WORD)(2 * g_prev.ch), wf.nAvgBytesPerSec = g_prev.rate * wf.nBlockAlign;
    if (getenv("SR_LAUNCHER_SHOT") || waveOutOpen(&g_prev.out, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        g_prev.out = nullptr;  /* tests make no sound */
        if (!getenv("SR_LAUNCHER_SHOT")) { preview_stop(); g_mus_msg = "No sound device to play the song on."; return; }
        g_prev.playing = true;
        g_prev.hdr = {};
        return;
    }
    g_prev.hdr = {};
    g_prev.hdr.lpData = (LPSTR)g_prev.pcm.data();
    g_prev.hdr.dwBufferLength = (DWORD)(g_prev.pcm.size() * 2);
    waveOutPrepareHeader(g_prev.out, &g_prev.hdr, sizeof g_prev.hdr);
    waveOutWrite(g_prev.out, &g_prev.hdr, sizeof g_prev.hdr);
    g_prev.playing = true;
}

/* ---- drawing ---- */
namespace mu {
const ImU32 night = IM_COL32(0x0E, 0x12, 0x22, 255), panel = IM_COL32(0x16, 0x1B, 0x30, 255), panel2 = IM_COL32(0x1E, 0x24, 0x40, 255),
            line = IM_COL32(0x2A, 0x31, 0x50, 255), ink = IM_COL32(0xE8, 0xEA, 0xF3, 255), ink2 = IM_COL32(0xA9, 0xAE, 0xC4, 255),
            ink3 = IM_COL32(0x6F, 0x75, 0x93, 255), gold = IM_COL32(0xE3, 0xA8, 0x2B, 255), gold_ink = IM_COL32(0x1A, 0x14, 0x05, 255),
            boost = IM_COL32(0x4F, 0xC3, 0xF7, 255), ok = IM_COL32(0x6F, 0xD3, 0x9B, 255);
const ImU32 palette[7] = {IM_COL32(0xE3, 0xA8, 0x2B, 255), IM_COL32(0x4F, 0xC3, 0xF7, 255), IM_COL32(0x6F, 0xD3, 0x9B, 255), IM_COL32(0xE2, 0x46, 0x8E, 255),
                          IM_COL32(0xA7, 0x8B, 0xFA, 255), IM_COL32(0xF9, 0x73, 0x16, 255), IM_COL32(0x94, 0xA3, 0xB8, 255)};
float u = 1;  /* one design pixel on screen */
ImDrawList* dl;
ImU32 fade(ImU32 c, float a) { return (c & 0x00FFFFFF) | ((ImU32)((c >> 24) * a) << 24); }
float width(ImFont* f, float px, const char* t, float spacing = 0) {
    float w = f->CalcTextSizeA(px * u, FLT_MAX, 0, t).x;
    return spacing > 0 ? w + spacing * px * u * (float)strlen(t) : w;
}
/* text at (x, y); maxw > 0: a text that does not fit ends in "..." (slide = true, used while the mouse is on a
 * song's row: it moves slowly to its end and back instead, so a long name can be read in full; the user liked both,
 * 2026-12-10). The page itself never scrolls sideways: the window cannot be narrower than the page.
 * spacing: extra space between letters in em (the design's small capital labels) */
float text(ImFont* f, float px, float x, float y, ImU32 col, const char* t, float maxw = 0, float spacing = 0, bool slide = false) {
    if (maxw > 0 && spacing <= 0) {
        const float full = f->CalcTextSizeA(px * u, FLT_MAX, 0, t).x;
        if (full > maxw && slide) {
            const float over = full - maxw + 6 * u, speed = 45 * u, pause = 0.9f;  /* pause, move, pause, move back */
            const float span = over / speed, cycle = 2 * (pause + span);
            float ph = fmodf((float)ImGui::GetTime(), cycle);
            float off = ph < pause ? 0 : ph < pause + span ? (ph - pause) * speed : ph < 2 * pause + span ? over : over - (ph - 2 * pause - span) * speed;
            dl->PushClipRect(ImVec2(x, y - 2), ImVec2(x + maxw, y + px * u * 1.6f), true);
            dl->AddText(f, px * u, ImVec2(x - off, y), col, t);
            dl->PopClipRect();
            return maxw;
        }
        if (full > maxw) {
            const float dots = f->CalcTextSizeA(px * u, FLT_MAX, 0, "\xE2\x80\xA6").x;
            size_t n = strlen(t), keep = 0;
            for (size_t i = 1; i <= n; i++) {
                if (i < n && ((unsigned char)t[i] & 0xC0) == 0x80) continue;  /* not inside a UTF-8 letter */
                if (f->CalcTextSizeA(px * u, FLT_MAX, 0, t, t + i).x + dots > maxw) break;
                keep = i;
            }
            while (keep && t[keep - 1] == ' ') keep--;
            std::string cut = std::string(t, keep) + "\xE2\x80\xA6";
            dl->AddText(f, px * u, ImVec2(x, y), col, cut.c_str());
            return f->CalcTextSizeA(px * u, FLT_MAX, 0, cut.c_str()).x;
        }
    }
    if (maxw > 0) dl->PushClipRect(ImVec2(x, y - 2), ImVec2(x + maxw, y + px * u * 1.6f), true);
    float w = 0;
    if (spacing > 0) {
        for (const char* p = t; *p; p++) {
            char one[2] = {*p, 0};
            dl->AddText(f, px * u, ImVec2(x + w, y), col, one);
            w += f->CalcTextSizeA(px * u, FLT_MAX, 0, one).x + spacing * px * u;
        }
    } else {
        dl->AddText(f, px * u, ImVec2(x, y), col, t);
        w = f->CalcTextSizeA(px * u, FLT_MAX, 0, t).x;
    }
    if (maxw > 0) dl->PopClipRect();
    return maxw > 0 ? std::min(w, maxw) : w;
}
void gradient(ImVec2 a, ImVec2 b, ImU32 c1, ImU32 c2, float r, ImDrawFlags fl = 0, int alpha = 255, bool diagonal = true) {
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, alpha), r, fl);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a, diagonal ? b : ImVec2(b.x, a.y), c1, c2);
}
void box(ImVec2 a, ImVec2 b, ImU32 fill, ImU32 border, float r) {
    if (fill >> 24) dl->AddRectFilled(a, b, fill, r);
    if (border >> 24) dl->AddRect(a, b, border, r, 1.0f);
}
bool hit(const char* id, ImVec2 a, ImVec2 b, bool* hover = nullptr) {
    ImGui::SetCursorScreenPos(a);
    bool h = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, b.x - a.x), std::max(1.0f, b.y - a.y)));
    if (hover) *hover = ImGui::IsItemHovered();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return h;
}
void dashed(ImVec2 a, ImVec2 b, ImU32 col, float r) {  /* a rounded box with a dashed border */
    float dash = 6 * u, gap = 4 * u, th = 1.5f;
    auto run = [&](ImVec2 p, ImVec2 q) {
        float len = sqrtf((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
        ImVec2 d((q.x - p.x) / len, (q.y - p.y) / len);
        for (float t = 0; t < len; t += dash + gap) {
            float e = std::min(len, t + dash);
            dl->AddLine(ImVec2(p.x + d.x * t, p.y + d.y * t), ImVec2(p.x + d.x * e, p.y + d.y * e), col, th);
        }
    };
    run(ImVec2(a.x + r, a.y), ImVec2(b.x - r, a.y));
    run(ImVec2(a.x + r, b.y), ImVec2(b.x - r, b.y));
    run(ImVec2(a.x, a.y + r), ImVec2(a.x, b.y - r));
    run(ImVec2(b.x, a.y + r), ImVec2(b.x, b.y - r));
    const float pi = 3.14159265f;
    dl->PathArcTo(ImVec2(a.x + r, a.y + r), r, pi, pi * 1.5f); dl->PathStroke(col, th);
    dl->PathArcTo(ImVec2(b.x - r, a.y + r), r, pi * 1.5f, pi * 2); dl->PathStroke(col, th);
    dl->PathArcTo(ImVec2(b.x - r, b.y - r), r, 0, pi * 0.5f); dl->PathStroke(col, th);
    dl->PathArcTo(ImVec2(a.x + r, b.y - r), r, pi * 0.5f, pi); dl->PathStroke(col, th);
}
void shuffle_icon(float x, float y, float s, ImU32 col) {  /* two crossing arrows */
    dl->AddLine(ImVec2(x, y), ImVec2(x + s, y + s), col, 1.3f);
    dl->AddLine(ImVec2(x, y + s), ImVec2(x + s, y), col, 1.3f);
    dl->AddLine(ImVec2(x + s, y), ImVec2(x + s - 3, y), col, 1.3f);
    dl->AddLine(ImVec2(x + s, y), ImVec2(x + s, y + 3), col, 1.3f);
    dl->AddLine(ImVec2(x + s, y + s), ImVec2(x + s - 3, y + s), col, 1.3f);
    dl->AddLine(ImVec2(x + s, y + s), ImVec2(x + s, y + s - 3), col, 1.3f);
}
std::string upper(std::string s) {
    for (char& c : s) c = (char)toupper((unsigned char)c);
    return s;
}
}  // namespace mu

bool music_busy() {  /* a conversion or a preview is still being prepared (SR_LAUNCHER_SHOT waits) */
    std::lock_guard<std::mutex> lk(g_conv_mu);
    return g_conv_running || (!g_prev.key.empty() && !g_prev.playing);
}
void music_test_setup() {
    mods_load();
    music_load();
    if (const char* c = getenv("SR_LAUNCHER_MUSIC_CAT")) g_mus_sel = std::clamp(atoi(c) - 1, 0, kNCats - 1);
    if (const wchar_t* add = _wgetenv(L"SR_LAUNCHER_MUSIC_ADD")) {
        std::vector<std::wstring> files;
        std::wstring all = add;
        for (size_t a = 0; a <= all.size();) {
            size_t e = all.find(L';', a);
            if (e == std::wstring::npos) e = all.size();
            if (e > a) files.push_back(all.substr(a, e - a));
            a = e + 1;
        }
        music_add(files, g_mus_sel);
    }
    MusicStage& m = g_mus[g_mus_sel];
    if (const char* set = getenv("SR_LAUNCHER_MUSIC_SET")) {
        for (const char* p = set; *p;) {
            int e = 0, v = 0;
            if (sscanf(p, "shuffle=%d", &v) == 1) m.shuffle = v != 0;
            else if (sscanf(p, "play=%d", &v) == 1) m.fixed = std::clamp(v - 1, -1, (int)m.songs.size() - 1);
            else if (sscanf(p, "%d=%d", &e, &v) == 2 && e >= 0 && e <= (int)m.songs.size()) (e ? m.songs[e - 1].w : m.orig) = v & 3;
            p += strcspn(p, ",");
            if (*p) p++;
        }
        music_save();
    }
    music_try_races();
    if (const char* pl = getenv("SR_LAUNCHER_MUSIC_PLAY")) {
        int e = atoi(pl);
        if (e >= 1 && e <= (int)m.songs.size()) preview_start(std::to_string(g_mus_sel) + ":" + m.songs[e - 1].key, m.songs[e - 1]);
    }
    if (const char* sim = getenv("SR_LAUNCHER_MUSIC_SIM"))
        write_text(widen(std::string(getenv("SR_LAUNCHER_SHOT")) + ".sim.txt"), music_sim_report(g_mus_sel, std::max(1, atoi(sim))));
}

/* Lists wrap around with a controller or the arrow keys, as the in-game menu's Up / Down does (user, 2026-12-10):
 * Down on the last row goes to the first, Up on the first to the last. The mouse wheel simply stops at the top and
 * the bottom (#85). Call inside the scrolling child, after its rows. */
void music_wrap_scroll() {
    ImGui::NavMoveRequestTryWrapping(ImGui::GetCurrentWindow(), ImGuiNavMoveFlags_WrapY);
}

void page_music(float) {
    using namespace mu;
    if (!g_mus_loaded) {
        music_load();
        music_try_races();
    }
    if (!g_mus_dropped.empty()) { music_add(g_mus_dropped, g_mus_sel); g_mus_dropped.clear(); }
    {  /* conversions finished since the last frame */
        std::lock_guard<std::mutex> lk(g_conv_mu);
        for (MusicStage& m : g_mus)
            for (MusicSong& g : m.songs) {
                if (g.state != 1) continue;
                auto it = g_conv_done.find(g.adx);
                if (it == g_conv_done.end() || it->second == 0) continue;
                g.state = it->second > 0 ? 0 : 2;
            }
    }
    for (MusicStage& m : g_mus)
        for (MusicSong& g : m.songs)
            if (!g.state && g.len < 0) g.len = std::max(0, adx_seconds(g.adx));
    preview_poll();

    ImFont *body = g_font, *semi = g_font_bold, *disp = g_font_title, *mono = g_font_mono;
    const ImVec2 org = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    /* Sizes follow the window, never smaller than comfortable to read (user, 2026-12-10: "it looks too small.
     * Scrolling is okay"): in a window too narrow for three columns at that size, "What plays next" goes under the
     * songs and the middle column scrolls. */
    const bool three = avail.x >= 1040.0f * kMusicScale * g_dpi - 2;  /* false only on screens narrower than kMusicWindowW */
    u = three ? std::min(avail.x / 1040.0f, 1.45f * g_dpi) : std::clamp(avail.x / 800.0f, 0.9f * g_dpi, 1.3f * g_dpi);
    const float W = three ? std::min(avail.x, 1240.0f * u) : avail.x, x0 = org.x + (avail.x - W) * 0.5f, y0 = org.y;
    dl = ImGui::GetWindowDrawList();
    MusicStage& m = g_mus[g_mus_sel];
    const MusCat& cat = kCats[g_mus_sel];
    bool changed = false;

    /* top bar: the mark, the title, the search box */
    gradient(ImVec2(x0, y0), ImVec2(x0 + 38 * u, y0 + 38 * u), gold, IM_COL32(0xF6, 0xD2, 0x71, 255), 10 * u);
    {  /* a note */
        float nx = x0 + 11 * u, ny = y0 + 9 * u;
        dl->AddCircleFilled(ImVec2(nx + 3 * u, ny + 16 * u), 3.2f * u, gold_ink);
        dl->AddCircleFilled(ImVec2(nx + 13 * u, ny + 13.5f * u), 3.2f * u, gold_ink);
        dl->AddLine(ImVec2(nx + 5.6f * u, ny + 16 * u), ImVec2(nx + 5.6f * u, ny + 3.5f * u), gold_ink, 1.8f * u);
        dl->AddLine(ImVec2(nx + 15.6f * u, ny + 13.5f * u), ImVec2(nx + 15.6f * u, ny + 1 * u), gold_ink, 1.8f * u);
        dl->AddQuadFilled(ImVec2(nx + 4.7f * u, ny + 3 * u), ImVec2(nx + 16.5f * u, ny + 0.4f * u), ImVec2(nx + 16.5f * u, ny + 4.4f * u), ImVec2(nx + 4.7f * u, ny + 7 * u), gold_ink);
    }
    text(disp, 22, x0 + 50 * u, y0 - 3 * u, ink, "Music");
    text(body, 12.5f, x0 + 50 * u, y0 + 23 * u, ink3, "Your own songs for every stage and menu. Changes apply at the next race.", W - 50 * u - 276 * u);
    {
        float sw = 260 * u, sx = x0 + W - sw, sh = 34 * u;
        box(ImVec2(sx, y0 + 2 * u), ImVec2(sx + sw, y0 + 2 * u + sh), panel, line, 10 * u);
        dl->AddCircle(ImVec2(sx + 18 * u, y0 + 2 * u + sh * 0.5f - 1 * u), 4.6f * u, ink2, 20, 1.6f * u);
        dl->AddLine(ImVec2(sx + 21.5f * u, y0 + 2 * u + sh * 0.5f + 2.5f * u), ImVec2(sx + 25 * u, y0 + 2 * u + sh * 0.5f + 6 * u), ink2, 1.6f * u);
        ImGui::PushFont(body, 14 * u);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
        ImGui::PushStyleColor(ImGuiCol_Text, ink);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, ink3);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2 * u, (sh - 14 * u * 1.25f) * 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
        ImGui::SetCursorScreenPos(ImVec2(sx + 32 * u, y0 + 2 * u));
        ImGui::SetNextItemWidth(sw - 40 * u);
        ImGui::InputTextWithHint("##find", "Find a song or stage", g_mus_find, sizeof g_mus_find);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);
        ImGui::PopFont();
    }

    const float foot_h = 24 * u, top = y0 + 50 * u, col_h = std::max(200.0f, avail.y - 50 * u - foot_h);
    const float rail_w = 220 * u, odds_w = 260 * u, gap = 16 * u, main_x = x0 + rail_w + gap;
    const float main_w = three ? W - rail_w - odds_w - 2 * gap : W - rail_w - gap;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 8 * u);

    /* ---- left: stages and menus ---- */
    std::string find = g_mus_find;
    for (char& c : find) c = (char)tolower((unsigned char)c);
    auto matches = [&](int c) {
        if (find.empty()) return true;
        std::string n = kCats[c].name;
        for (char& ch : n) ch = (char)tolower((unsigned char)ch);
        if (n.find(find) != std::string::npos) return true;
        for (const MusicSong& g : g_mus[c].songs) {
            std::string t = g.title;
            for (char& ch : t) ch = (char)tolower((unsigned char)ch);
            if (t.find(find) != std::string::npos) return true;
        }
        return false;
    };
    {
        int shown = 0;
        for (int c = 0; c < kNCats; c++) shown += matches(c);
        float item = 26 * u, need = 16 * u + shown * (item + 1 * u) + 2 * 30 * u;
        float h = std::min(col_h, need);
        box(ImVec2(x0, top), ImVec2(x0 + rail_w, top + h), panel, line, 14 * u);
        ImGui::SetCursorScreenPos(ImVec2(x0, top + 1));
        ImGui::BeginChild("mus_rail", ImVec2(rail_w, h - 2), ImGuiChildFlags_None);
        dl = ImGui::GetWindowDrawList();
        float x = x0 + 10 * u, y = ImGui::GetCursorScreenPos().y + 6 * u, w = rail_w - 20 * u - (need > col_h ? 6 * u : 0);  /* room for the scroll bar */
        for (int group = 0; group < 2; group++) {
            bool any = false;
            for (int c = 0; c < kNCats; c++) {
                if (kCats[c].menu != (group == 1) || !matches(c)) continue;
                if (!any) {
                    y += group ? 10 * u : 4 * u;
                    text(disp, 11, x + 8 * u, y, ink3, group ? "MENUS" : "STAGES", 0, 0.14f);
                    y += 11 * u + 8 * u;
                    any = true;
                }
                ImGui::PushID(c);
                bool hov = false, sel = c == g_mus_sel;
                ImVec2 a(x, y), b(x + w, y + item);
                if (hit("cat", a, b, &hov) && !sel) {
                    g_mus_sel = c;
                    g_mus_msg.clear();
                    music_try_races();
                }
                if (sel || hov) box(a, b, panel2, sel ? line : 0, 9 * u);
                float cs = 22 * u, cy = y + (item - cs) * 0.5f;
                gradient(ImVec2(x + 8 * u, cy), ImVec2(x + 8 * u + cs, cy + cs), kCats[c].c1, kCats[c].c2, 7 * u);
                float tw = width(disp, 10.5f, kCats[c].tile);
                text(disp, 10.5f, x + 8 * u + (cs - tw) * 0.5f + 0.5f, cy + (cs - 10.5f * u * 1.25f) * 0.5f + 1, IM_COL32(0, 0, 0, 90), kCats[c].tile);
                text(disp, 10.5f, x + 8 * u + (cs - tw) * 0.5f, cy + (cs - 10.5f * u * 1.25f) * 0.5f, IM_COL32_WHITE, kCats[c].tile);
                int n = (int)g_mus[c].songs.size();
                text(body, 14, x + 8 * u + cs + 10 * u, y + (item - 14 * u * 1.3f) * 0.5f, sel || hov ? ink : ink2, kCats[c].name, w - cs - 62 * u);
                if (n) {
                    char t[8];
                    snprintf(t, sizeof t, "%d", n);
                    float nw = width(mono, 11, t);
                    text(mono, 11, b.x - 8 * u - nw, y + (item - 11 * u * 1.2f) * 0.5f, ink3, t);
                    if (g_mus[c].shuffle) {
                        if (body->IsGlyphInFont((ImWchar)0x292E)) text(body, 12, b.x - 8 * u - nw - 15 * u, y + (item - 12 * u * 1.3f) * 0.5f, boost, "\xE2\xA4\xAE");
                        else shuffle_icon(b.x - 8 * u - nw - 13 * u, y + item * 0.5f - 3 * u, 6 * u, boost);
                    }
                }
                ImGui::PopID();
                y += item + 1 * u;
            }
        }
        if (!shown) text(body, 13, x + 8 * u, y + 6 * u, ink3, "Nothing found.");
        ImGui::SetCursorScreenPos(ImVec2(x0, y + 2 * u));
        ImGui::Dummy(ImVec2(1, 1));
        music_wrap_scroll();
        ImGui::EndChild();
    }

    /* ---- "What plays next": a panel at (ox, oy), ow wide, drawn in the current window; returns its bottom. `wide`:
     * the five sample races go beside the chances instead of under them. ---- */
    auto draw_odds = [&](float ox, float oy, float ow, bool wide) -> float {
        MusicStage& mm = g_mus[g_mus_sel];
        std::vector<float> ch2 = music_chances(mm);
        const int n = (int)mm.songs.size() + 1;
        const float pad = 16 * u, iw = ow - 2 * pad, lw = wide ? (iw - 20 * u) * 0.5f : iw;
        dl = ImGui::GetWindowDrawList();
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        float x = ox + pad, y = oy + pad;
        text(disp, 15, x, y - 2 * u, ink, "What plays next");
        ImGui::SetCursorScreenPos(ImVec2(x, y + 20 * u));
        ImGui::PushFont(body, 12.5f * u);
        ImGui::PushStyleColor(ImGuiCol_Text, ink3);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + lw);
        if (mm.shuffle) ImGui::Text("Chance for each race at %s. The same song never plays twice in a row.", kCats[g_mus_sel].name);
        else ImGui::TextUnformatted("Shuffle is off: one song every time.");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        y = ImGui::GetCursorScreenPos().y + 12 * u;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + lw, y + 12 * u), night, 6 * u);
        {
            float sx = x;
            int firstv = -1, lastv = -1;
            for (int e = 0; e < n; e++) if (ch2[e] > 0) { if (firstv < 0) firstv = e; lastv = e; }
            for (int e = 0; e < n; e++) {
                if (ch2[e] <= 0) continue;
                float sw = lw * ch2[e];
                ImDrawFlags fl = (e == firstv ? ImDrawFlags_RoundCornersLeft : 0) | (e == lastv ? ImDrawFlags_RoundCornersRight : 0);
                dl->AddRectFilled(ImVec2(sx, y), ImVec2(std::min(x + lw, sx + sw + 0.5f), y + 12 * u), palette[e % 7], fl ? 6 * u : 0, fl ? fl : ImDrawFlags_RoundCornersNone);
                sx += sw;
            }
        }
        y += 12 * u + 14 * u;
        for (int e = 0; e < n; e++) {
            dl->AddRectFilled(ImVec2(x, y + 3 * u), ImVec2(x + 10 * u, y + 13 * u), ch2[e] > 0 ? palette[e % 7] : line, 3 * u);
            char t[12];
            snprintf(t, sizeof t, "%d%%", (int)(ch2[e] * 100 + 0.5f));
            float pw2 = width(mono, 12, t);
            text(body, 12.5f, x + 18 * u, y, ink2, e ? mm.songs[e - 1].title.c_str() : "Original game song", lw - 18 * u - pw2 - 8 * u);
            text(mono, 12, x + lw - pw2, y + 1 * u, ink, t);
            y += 22 * u;
        }
        float rx = x, ry = y + 6 * u, rw = iw;
        if (wide) rx = x + lw + 20 * u, ry = oy + pad, rw = iw - lw - 20 * u;
        for (size_t r = 0; r < g_mus_races.size(); r++) {
            box(ImVec2(rx, ry), ImVec2(rx + rw, ry + 32 * u), night, line, 9 * u);
            char t[16];
            snprintf(t, sizeof t, "RACE %d", (int)r + 1);
            text(disp, 11, rx + 10 * u, ry + (32 * u - 11 * u * 1.25f) * 0.5f, ink3, t, 0, 0.1f);
            text(body, 12.5f, rx + 72 * u, ry + (32 * u - 12.5f * u * 1.3f) * 0.5f, ink, g_mus_races[r].c_str(), rw - 80 * u);
            ry += 38 * u;
        }
        float bottom = std::max(y, ry - 6 * u) + pad - 4 * u;
        dl->ChannelsSetCurrent(0);
        box(ImVec2(ox, oy), ImVec2(ox + ow, bottom), panel, line, 14 * u);
        dl->ChannelsMerge();
        return bottom;
    };

    /* ---- middle: the chosen stage or menu ---- */
    std::vector<float> chance = music_chances(m);
    const int entries = (int)m.songs.size() + 1;
    {
        const float hero_h = 128 * u, bar_h = 50 * u, row_h = 50 * u, row_gap = 4 * u, drop_h = 78 * u;
        float need = hero_h + bar_h + entries * (row_h + row_gap) + 6 * u + drop_h + 22 * u + (g_mus_msg.empty() ? 0 : 24 * u);
        ImGui::SetCursorScreenPos(ImVec2(main_x, top));
        ImGui::BeginChild("mus_main", ImVec2(main_w, col_h), ImGuiChildFlags_None);
        dl = ImGui::GetWindowDrawList();
        const float mx = main_x + 1, mw = main_w - 2;
        box(ImVec2(main_x, ImGui::GetCursorScreenPos().y), ImVec2(main_x + main_w, ImGui::GetCursorScreenPos().y + need), panel, line, 14 * u);
        float y = ImGui::GetCursorScreenPos().y;
        /* hero */
        gradient(ImVec2(mx, y), ImVec2(mx + mw, y + hero_h), cat.c1, cat.c2, 13 * u, ImDrawFlags_RoundCornersTop, 140, false);
        dl->AddRectFilledMultiColor(ImVec2(mx, y + hero_h * 0.2f), ImVec2(mx + mw, y + hero_h + 1), fade(panel, 0), fade(panel, 0), panel, panel);
        float cv = 92 * u, cx = mx + 22 * u, cy = y + 22 * u;
        dl->AddRectFilled(ImVec2(cx + 2 * u, cy + 8 * u), ImVec2(cx + cv + 2 * u, cy + cv + 10 * u), IM_COL32(0, 0, 0, 60), 16 * u);
        gradient(ImVec2(cx, cy), ImVec2(cx + cv, cy + cv), cat.c1, cat.c2, 14 * u);
        float tw = width(disp, 30, cat.tile);
        text(disp, 30, cx + (cv - tw) * 0.5f, cy + (cv - 30 * u * 1.25f) * 0.5f, IM_COL32_WHITE, cat.tile);
        float hx = cx + cv + 18 * u;
        text(disp, 11, hx, cy + 16 * u, ink2, cat.menu ? "MENU" : "STAGE", 0, 0.14f);
        text(disp, 32, hx, cy + 30 * u, ink, cat.name, mx + mw - hx - 16 * u);
        char sub[160];
        int ns = (int)m.songs.size();
        if (cat.menu) snprintf(sub, sizeof sub, "Menu music \xC2\xB7 %d song%s added", ns, ns == 1 ? "" : "s");
        else snprintf(sub, sizeof sub, "Stage %d \xC2\xB7 %s half of the Grand Prix \xC2\xB7 %d song%s added", g_mus_sel + 1, g_mus_sel < 8 ? "first" : "second", ns, ns == 1 ? "" : "s");
        text(body, 13, hx, cy + 72 * u, ink2, sub, mx + mw - hx - 16 * u);
        y += hero_h;
        /* shuffle switch, Try 5 races */
        {
            float bx = mx + 22 * u, by = y + 4 * u, bh = 34 * u;
            float lw = width(semi, 14, "Shuffle every race"), tgw = 6 * u + 38 * u + 10 * u + lw + 14 * u;
            bool hov;
            if (hit("shuffle", ImVec2(bx, by), ImVec2(bx + tgw, by + bh), &hov)) {
                m.shuffle = !m.shuffle;
                changed = true;
            }
            box(ImVec2(bx, by), ImVec2(bx + tgw, by + bh), panel2, hov ? ink3 : line, bh * 0.5f);
            float sy = by + (bh - 22 * u) * 0.5f;
            dl->AddRectFilled(ImVec2(bx + 6 * u, sy), ImVec2(bx + 44 * u, sy + 22 * u), m.shuffle ? boost : line, 11 * u);
            dl->AddCircleFilled(ImVec2(bx + 6 * u + (m.shuffle ? 27 : 11) * u, sy + 11 * u), 8 * u, IM_COL32_WHITE, 24);
            text(semi, 14, bx + 54 * u, by + (bh - 14 * u * 1.3f) * 0.5f, ink, "Shuffle every race");
            float tx = bx + tgw + 10 * u, tbw = width(semi, 14, "Try 5 races") + 28 * u;
            if (hit("try", ImVec2(tx, by), ImVec2(tx + tbw, by + bh), &hov)) music_try_races();
            box(ImVec2(tx, by), ImVec2(tx + tbw, by + bh), panel2, hov ? ink3 : line, 10 * u);
            text(semi, 14, tx + 14 * u, by + (bh - 14 * u * 1.3f) * 0.5f, ink, "Try 5 races");
            const char* nt = m.shuffle ? "Each song plays as often as you set it." : "Always plays the song you choose.";
            float nw = width(body, 12.5f, nt), nx = mx + mw - 22 * u - nw;
            if (nx > tx + tbw + 10 * u) text(body, 12.5f, nx, by + (bh - 12.5f * u * 1.3f) * 0.5f, ink3, nt);
        }
        y += bar_h;
        /* the songs */
        static const char* const kNames[4] = {"Off", "Rare", "Normal", "Often"};
        int remove = -1;
        for (int e = 0; e < entries; e++) {
            ImGui::PushID(e);
            MusicSong* g = e ? &m.songs[e - 1] : nullptr;
            int wv = music_weight(m, e);
            bool off = m.shuffle && wv == 0;
            ImVec2 a(mx + 12 * u, y), b(mx + mw - 12 * u, y + row_h);
            bool row_hov = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            if (row_hov) box(a, b, panel2, 0, 10 * u);
            /* right to left: the control, the tag */
            float right = b.x - 10 * u;
            if (m.shuffle) {
                float bw[4], total = 4 * u;
                for (int k = 0; k < 4; k++) { bw[k] = width(semi, 12, kNames[k]) + 16 * u; total += bw[k]; }
                float sx = right - total, sy = y + (row_h - 28 * u) * 0.5f;
                box(ImVec2(sx, sy), ImVec2(right, sy + 28 * u), night, line, 8 * u);
                float kx = sx + 2 * u;
                for (int k = 0; k < 4; k++) {
                    ImGui::PushID(k);
                    bool hov;
                    ImVec2 ka(kx, sy + 2 * u), kb(kx + bw[k], sy + 26 * u);
                    if (hit("w", ka, kb, &hov) && wv != k) {
                        if (g) g->w = k; else m.orig = k;
                        changed = true;
                    }
                    bool on = wv == k;
                    if (on) box(ka, kb, panel2, line, 6 * u);
                    text(semi, 12, kx + 8 * u, sy + (28 * u - 12 * u * 1.3f) * 0.5f, on ? (k == 3 ? gold : k == 0 ? ink3 : ink) : hov ? ink2 : ink3, kNames[k]);
                    ImGui::PopID();
                    kx += bw[k];
                }
                right = sx - 12 * u;
            } else {
                bool chosen = m.fixed == e - 1;
                const char* lab = chosen ? "Playing" : "Use this";
                float pw2 = width(semi, 12, lab) + 20 * u, sy = y + (row_h - 28 * u) * 0.5f;
                bool hov;
                if (hit("use", ImVec2(right - pw2, sy), ImVec2(right, sy + 28 * u), &hov) && !chosen) {
                    m.fixed = e - 1;
                    changed = true;
                }
                box(ImVec2(right - pw2, sy), ImVec2(right, sy + 28 * u), chosen ? gold : night, chosen ? gold : hov ? ink3 : line, 8 * u);
                text(semi, 12, right - pw2 + 10 * u, sy + (28 * u - 12 * u * 1.3f) * 0.5f, chosen ? gold_ink : ink2, lab);
                right -= pw2 + 12 * u;
            }
            {
                std::string tag = "ORIGINAL";
                ImU32 tc = gold, tb = fade(gold, 0.4f);
                if (g) {
                    bool mine = g->pack == "My Music";
                    if (g->state == 1) tag = "CONVERTING", tc = boost, tb = fade(boost, 0.35f);
                    else if (mine) tag = "MY SONGS", tc = ok, tb = fade(ok, 0.35f);
                    else {
                        tag = upper(g->pack_title.size() > 20 ? g->pack_title.substr(0, 19) + "." : g->pack_title);
                        tc = ink2, tb = line;
                    }
                }
                float tgw = width(mono, 10.5f, tag.c_str()) + 12 * u, th = 20 * u, ty = y + (row_h - th) * 0.5f;
                if (right - tgw > a.x + 190 * u) {
                    box(ImVec2(right - tgw, ty), ImVec2(right, ty + th), 0, tb, 5 * u);
                    text(mono, 10.5f, right - tgw + 6 * u, ty + (th - 10.5f * u * 1.2f) * 0.5f, tc, tag.c_str());
                    right -= tgw + 12 * u;
                }
            }
            /* play */
            float pr = 17 * u;
            ImVec2 pc(a.x + 10 * u + pr, y + row_h * 0.5f);
            std::string pkey = g ? std::to_string(g_mus_sel) + ":" + g->key : "";
            bool is_on = g && g_prev.key == pkey;
            bool hov = false;
            if (g && hit("play", ImVec2(pc.x - pr, pc.y - pr), ImVec2(pc.x + pr, pc.y + pr), &hov)) {
                if (is_on) preview_stop();
                else preview_start(pkey, *g);
            }
            float al = off ? 0.45f : 1.0f;
            dl->AddCircleFilled(pc, pr, is_on ? gold : night, 32);
            dl->AddCircle(pc, pr, is_on ? gold : hov ? ink3 : line, 32, 1.0f);
            ImU32 gc = fade(is_on ? gold_ink : g ? ink : ink3, al);
            if (is_on && g_prev.playing) {
                dl->AddRectFilled(ImVec2(pc.x - 4.5f * u, pc.y - 5 * u), ImVec2(pc.x - 1.5f * u, pc.y + 5 * u), gc, 1);
                dl->AddRectFilled(ImVec2(pc.x + 1.5f * u, pc.y - 5 * u), ImVec2(pc.x + 4.5f * u, pc.y + 5 * u), gc, 1);
            } else if (is_on) {  /* being read */
                for (int k = 0; k < 3; k++) dl->AddCircleFilled(ImVec2(pc.x + (k - 1) * 5 * u, pc.y), 1.6f * u, gc);
            } else
                dl->AddTriangleFilled(ImVec2(pc.x - 3.5f * u, pc.y - 5.5f * u), ImVec2(pc.x - 3.5f * u, pc.y + 5.5f * u), ImVec2(pc.x + 6 * u, pc.y), gc);
            if (hov) ImGui::SetTooltip("%s", is_on ? "Stop" : "Listen to this song");
            /* title, file and length */
            float tx = a.x + 10 * u + 2 * pr + 12 * u, tmax = right - tx;
            std::string second = "Kept from the disc";
            if (g) {
                second = g->file;
                if (g->len >= 0) {
                    char t[24];
                    snprintf(t, sizeof t, " \xC2\xB7 %d:%02d", g->len / 60, g->len % 60);
                    second += t;
                } else if (g->state == 2) second += " \xC2\xB7 converted the first time it plays";
            }
            text(semi, 14, tx, y + 7 * u, fade(ink, al), g ? g->title.c_str() : "Original game song", tmax, 0, row_hov);
            text(body, 12.5f, tx, y + 27 * u, fade(ink3, al), second.c_str(), tmax, 0, row_hov);
            if (g && g->pack == "My Music" && row_hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("song");
            ImGui::PushFont(body, 14 * u);
            if (ImGui::BeginPopup("song")) {
                if (ImGui::MenuItem("Remove this song")) remove = e - 1;
                if (ImGui::MenuItem("Show it in its folder")) open_in_explorer(music_my_dir(g_mus_sel));
                ImGui::EndPopup();
            }
            ImGui::PopFont();
            ImGui::PopID();
            y += row_h + row_gap;
        }
        /* the drop zone */
        y += 6 * u;
        {
            ImVec2 a(mx + 12 * u, y), b(mx + mw - 12 * u, y + drop_h);
            dashed(a, b, line, 12 * u);
            float ix = a.x + 18 * u, iy = y + (drop_h - 28 * u) * 0.5f;  /* the upload icon */
            dl->AddLine(ImVec2(ix + 14 * u, iy + 17 * u), ImVec2(ix + 14 * u, iy + 4 * u), ink2, 1.8f * u);
            dl->AddLine(ImVec2(ix + 14 * u, iy + 4 * u), ImVec2(ix + 9 * u, iy + 9 * u), ink2, 1.8f * u);
            dl->AddLine(ImVec2(ix + 14 * u, iy + 4 * u), ImVec2(ix + 19 * u, iy + 9 * u), ink2, 1.8f * u);
            dl->AddLine(ImVec2(ix + 5 * u, iy + 17 * u), ImVec2(ix + 5 * u, iy + 23 * u), ink2, 1.8f * u);
            dl->AddLine(ImVec2(ix + 5 * u, iy + 23 * u), ImVec2(ix + 23 * u, iy + 23 * u), ink2, 1.8f * u);
            dl->AddLine(ImVec2(ix + 23 * u, iy + 23 * u), ImVec2(ix + 23 * u, iy + 17 * u), ink2, 1.8f * u);
            float bw = width(semi, 14, "Add songs\xE2\x80\xA6") + 28 * u, bh = 34 * u;
            ImVec2 ba(b.x - 16 * u - bw, y + (drop_h - bh) * 0.5f), bb(b.x - 16 * u, y + (drop_h + bh) * 0.5f);
            bool hov;
            if (hit("add", ba, bb, &hov)) {
                std::vector<std::wstring> f = pick_songs(GetActiveWindow());
                if (!f.empty()) g_mus_dropped = f;  /* added at the start of the next frame */
            }
            box(ba, bb, hov ? IM_COL32(0xF0, 0xBA, 0x45, 255) : gold, 0, 10 * u);
            text(semi, 14, ba.x + 14 * u, ba.y + (bh - 14 * u * 1.3f) * 0.5f, gold_ink, "Add songs\xE2\x80\xA6");
            float tx = ix + 28 * u + 14 * u, tmax = ba.x - tx - 10 * u, ty = y + (drop_h - 40 * u) * 0.5f;
            dl->PushClipRect(ImVec2(tx, y), ImVec2(tx + tmax, y + drop_h), true);
            float w1 = text(semi, 14, tx, ty, ink, "Drop songs here");
            char t[96];
            snprintf(t, sizeof t, " to add them to %s.", cat.name);
            text(body, 14, tx + w1, ty, ink2, t);
            const char* fmts = "MP3 \xC2\xB7 OGG \xC2\xB7 FLAC \xC2\xB7 WAV \xC2\xB7 ADX \xE2\x80\x94 converted once, kept for next time";
            float fpx = 11;
            while (fpx > 8.5f && width(mono, fpx, fmts) > tmax) fpx -= 0.5f;  /* narrow windows: smaller, never cut off */
            text(mono, fpx, tx, ty + 24 * u, ink3, fmts);
            dl->PopClipRect();
        }
        y += drop_h + 8 * u;
        if (!g_mus_msg.empty()) {
            text(body, 13, mx + 14 * u, y, ok, g_mus_msg.c_str(), mw - 28 * u);
            y += 22 * u;
        }
        if (changed) {
            music_save();
            music_try_races();
        }
        if (!three) y = draw_odds(main_x, y + 30 * u, main_w, true);  /* under the songs; this column scrolls */
        ImGui::SetCursorScreenPos(ImVec2(mx, y + 4 * u));
        ImGui::Dummy(ImVec2(1, 1));
        if (const char* sc = getenv("SR_LAUNCHER_SHOT") ? getenv("SR_LAUNCHER_MUSIC_SCROLL") : nullptr) {
            /* testing: "1" shows the lower part; "wrap" goes to the bottom, then turns the wheel down once more
             * (the picture must still show the bottom: the wheel stops at the end, #85) */
            static int frame;
            frame++;
            if (!strcmp(sc, "wrap")) {
                if (frame == 3) ImGui::SetScrollY(ImGui::GetScrollMaxY());
                if (frame >= 3) ImGui::GetIO().AddMousePosEvent(main_x + main_w * 0.5f, top + col_h * 0.5f);
                if (frame == 12) ImGui::GetIO().AddMouseWheelEvent(0, -1);
            } else
                ImGui::SetScrollY(ImGui::GetScrollMaxY());
        }
        music_wrap_scroll();
        ImGui::EndChild();
        if (remove >= 0) {
            preview_stop();
            music_remove(g_mus_sel, remove);
        }
    }

    /* ---- right (wide windows): what plays next ---- */
    if (three) {
        float ox = x0 + W - odds_w;
        ImGui::SetCursorScreenPos(ImVec2(ox, top));
        ImGui::BeginChild("mus_odds", ImVec2(odds_w, col_h), ImGuiChildFlags_None);
        float bottom = draw_odds(ox, ImGui::GetCursorScreenPos().y, odds_w, false);
        ImGui::SetCursorScreenPos(ImVec2(ox, bottom));
        ImGui::Dummy(ImVec2(1, 1));
        ImGui::EndChild();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    /* footer */
    dl = ImGui::GetWindowDrawList();
    float fy = y0 + avail.y - foot_h + 10 * u;
    float fx = x0 + text(semi, 12.5f, x0, fy, ink2, "No songs are included.");
    fx += text(body, 12.5f, fx, fy, ink3, " Add music you own or downloaded yourself.") + 22 * u;
    /* song packs on / off here (user, 2026-12-12: music has its own page, not the Mods list) */
    int packs = 0, packs_on = 0;
    for (const Mod& m : g_mods) if (m.kind == MK_MUSIC) { packs++; packs_on += m.on; }
    if (packs) {
        char lbl[64];
        snprintf(lbl, sizeof lbl, "Song packs (%d of %d on)", packs_on, packs);
        ImGui::SetCursorScreenPos(ImVec2(fx, fy - 4 * u));
        if (ImGui::SmallButton(lbl)) ImGui::OpenPopup("song_packs");
        fx += ImGui::GetItemRectSize().x + 16 * u;
        if (ImGui::BeginPopup("song_packs")) {
            ImGui::TextUnformatted("Song packs: off = their songs do not play");
            ImGui::Separator();
            for (int i = 0; i < (int)g_mods.size(); i++) {
                if (g_mods[i].kind != MK_MUSIC) continue;
                ImGui::PushID(i);
                bool on = g_mods[i].on;
                if (ImGui::Checkbox(g_mods[i].title.c_str(), &on)) {
                    g_mods[i].on = on;
                    mods_save();
                    g_mus_loaded = false;  /* the page reads the songs again */
                }
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
    }
    text(body, 12.5f, fx, fy, ink3, "Each pack is a folder in mods\\ with songs in music\\<stage or menu>\\.", x0 + W - fx);
    ImGui::SetCursorScreenPos(ImVec2(org.x, org.y + avail.y - 2));
    ImGui::Dummy(ImVec2(1, 1));
}

/* ---------------------------------------------------------------- saves\controls.ini (the game's button map) */

/* the inputs, names and defaults of runtime/src/platform/host/input_sdl.c (controls_load). Keys are SDL key names,
 * controller buttons SDL controller button names (+ lefttrigger / righttrigger); pad nullptr = keyboard only */
struct Bind { const char* id; const char* label; const char* key; const char* pad; };
const Bind kBinds[] = {
    {"A", "A", "J", "a"}, {"B", "B", "K", "b"}, {"X", "X", "L", "x"}, {"Y", "Y", "I", "y"},
    {"Z", "Z", "P", "rightshoulder"}, {"L", "L", "U", "lefttrigger"}, {"R", "R", "O", "righttrigger"},
    {"START", "START", "Return", "start"}, {"DPAD_UP", "D-pad up", "T", "dpup"},
    {"DPAD_DOWN", "D-pad down", "G", "dpdown"}, {"DPAD_LEFT", "D-pad left", "F", "dpleft"},
    {"DPAD_RIGHT", "D-pad right", "H", "dpright"}, {"STICK_UP", "Stick up", "W", nullptr},
    {"STICK_DOWN", "Stick down", "S", nullptr}, {"STICK_LEFT", "Stick left", "A", nullptr},
    {"STICK_RIGHT", "Stick right", "D", nullptr}, {"C_UP", "C-stick up", "Up", nullptr},
    {"C_DOWN", "C-stick down", "Down", nullptr}, {"C_LEFT", "C-stick left", "Left", nullptr},
    {"C_RIGHT", "C-stick right", "Right", nullptr}, {"CHAT", "Room chat", "/", nullptr}};
constexpr int kNBinds = (int)(sizeof kBinds / sizeof kBinds[0]);
std::string g_key[kNBinds], g_pad[kNBinds];
bool g_ctl_dirty;

/* controller buttons: SDL name, what the launcher shows (Xbox layout), XInput bit (0: read from the triggers) */
struct PadButton { const char* sdl; const char* shown; unsigned xinput; };
const PadButton kPadButtons[] = {
    {"a", "A (bottom)", 0x1000}, {"b", "B (right)", 0x2000}, {"x", "X (left)", 0x4000}, {"y", "Y (top)", 0x8000},
    {"leftshoulder", "LB", 0x0100}, {"rightshoulder", "RB", 0x0200}, {"lefttrigger", "LT", 0},
    {"righttrigger", "RT", 0}, {"start", "Start / Menu", 0x0010}, {"back", "Back / View", 0x0020},
    {"leftstick", "Left stick press", 0x0040}, {"rightstick", "Right stick press", 0x0080},
    {"dpup", "D-pad up", 0x0001}, {"dpdown", "D-pad down", 0x0002}, {"dpleft", "D-pad left", 0x0004},
    {"dpright", "D-pad right", 0x0008}, {"none", "(none)", 0}};
const char* pad_shown(const std::string& sdl) {
    for (const PadButton& b : kPadButtons)
        if (sdl == b.sdl) return b.shown;
    return sdl.c_str();
}

void controls_defaults() {
    for (int i = 0; i < kNBinds; i++) {
        g_key[i] = kBinds[i].key;
        g_pad[i] = kBinds[i].pad ? kBinds[i].pad : "";
    }
}
/* lines this page does not edit (ports 2 to 4 and each port's device, set in the game's F1 menu: "p2.key.A=",
 * "p1.device="; the chat key): kept as they are when the file is written again */
std::string g_ctl_other;
void controls_load() {
    controls_defaults();
    g_ctl_other.clear();
    for (const std::string& l : split_lines(read_text(path(L"saves\\controls.ini")))) {
        size_t eq = l.find('=');
        if (eq != std::string::npos && ((l.size() > 3 && l[0] == 'p' && l[1] >= '1' && l[1] <= '4' && l[2] == '.') ||
                                        !l.compare(0, 9, "key.CHAT="))) {
            bool own = false;  /* key.CHAT only if this page has no such row */
            if (l[0] == 'k')
                for (int i = 0; i < kNBinds; i++) own = own || std::string("CHAT") == kBinds[i].id;
            if (!own) {
                g_ctl_other += l + "\n";
                continue;
            }
        }
        if (eq == std::string::npos || l.size() < 4 || (l.compare(0, 4, "key.") && l.compare(0, 4, "pad."))) continue;
        std::string id = l.substr(4, eq - 4), v = l.substr(eq + 1);
        for (int i = 0; i < kNBinds; i++)
            if (id == kBinds[i].id) {
                if (l[0] == 'k') g_key[i] = v;
                else if (kBinds[i].pad) g_pad[i] = v;
            }
    }
}
void controls_save() {
    CreateDirectoryW(path(L"saves").c_str(), nullptr);
    std::string s = "# Button map for the PC version (saved by the launcher's Controls page). key.* = SDL key names,\n"
                    "# pad.* = SDL controller buttons (a b x y leftshoulder rightshoulder lefttrigger righttrigger start\n"
                    "# back leftstick rightstick dpup dpdown dpleft dpright) or none. Delete this file for the defaults.\n";
    for (int i = 0; i < kNBinds; i++) s += std::string("key.") + kBinds[i].id + "=" + g_key[i] + "\n";
    for (int i = 0; i < kNBinds; i++)
        if (kBinds[i].pad) s += std::string("pad.") + kBinds[i].id + "=" + g_pad[i] + "\n";
    s += g_ctl_other;
    write_text(path(L"saves\\controls.ini"), s);
    g_ctl_dirty = false;
}

/* the SDL key name of an ImGui key ("" for keys the game cannot use here) */
std::string sdl_key_name(ImGuiKey k) {
    if ((k >= ImGuiKey_A && k <= ImGuiKey_Z) || (k >= ImGuiKey_0 && k <= ImGuiKey_9) || (k >= ImGuiKey_F2 && k <= ImGuiKey_F10) ||
        k == ImGuiKey_F12)
        return ImGui::GetKeyName(k);  /* F1 (menu) and F11 (fullscreen) are the port's own */
    if (k >= ImGuiKey_Keypad0 && k <= ImGuiKey_Keypad9) return "Keypad " + std::to_string(k - ImGuiKey_Keypad0);
    static const struct { ImGuiKey k; const char* n; } t[] = {
        {ImGuiKey_Enter, "Return"}, {ImGuiKey_Space, "Space"}, {ImGuiKey_Tab, "Tab"}, {ImGuiKey_Backspace, "Backspace"},
        {ImGuiKey_LeftShift, "Left Shift"}, {ImGuiKey_RightShift, "Right Shift"}, {ImGuiKey_LeftCtrl, "Left Ctrl"},
        {ImGuiKey_RightCtrl, "Right Ctrl"}, {ImGuiKey_LeftAlt, "Left Alt"}, {ImGuiKey_RightAlt, "Right Alt"},
        {ImGuiKey_UpArrow, "Up"}, {ImGuiKey_DownArrow, "Down"}, {ImGuiKey_LeftArrow, "Left"}, {ImGuiKey_RightArrow, "Right"},
        {ImGuiKey_Comma, ","}, {ImGuiKey_Period, "."}, {ImGuiKey_Slash, "/"}, {ImGuiKey_Semicolon, ";"},
        {ImGuiKey_Apostrophe, "'"}, {ImGuiKey_LeftBracket, "["}, {ImGuiKey_RightBracket, "]"}, {ImGuiKey_Backslash, "\\"},
        {ImGuiKey_Minus, "-"}, {ImGuiKey_Equal, "="}, {ImGuiKey_GraveAccent, "`"}, {ImGuiKey_Insert, "Insert"},
        {ImGuiKey_Delete, "Delete"}, {ImGuiKey_Home, "Home"}, {ImGuiKey_End, "End"}, {ImGuiKey_PageUp, "PageUp"},
        {ImGuiKey_PageDown, "PageDown"}, {ImGuiKey_KeypadEnter, "Keypad Enter"}, {ImGuiKey_CapsLock, "CapsLock"}};
    for (auto& e : t)
        if (e.k == k) return e.n;
    return "";
}

/* XInput (Xbox-style controllers), loaded when present, for "press a controller button" */
struct XInputPad { WORD buttons; BYTE lt, rt; };
DWORD(WINAPI* g_xinput_get)(DWORD, void*);
bool read_xinput(DWORD user, XInputPad* p) {
    static bool tried;
    if (!tried) {
        tried = true;
        HMODULE m = LoadLibraryW(L"xinput1_4.dll");
        if (!m) m = LoadLibraryW(L"xinput9_1_0.dll");
        if (m) g_xinput_get = (DWORD(WINAPI*)(DWORD, void*))GetProcAddress(m, "XInputGetState");
    }
    struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } st = {};
    if (!g_xinput_get || g_xinput_get(user, &st) != 0) return false;
    *p = {st.buttons, st.lt, st.rt};
    return true;
}
/* the controller button pressed since the last call (SDL name), or "" */
std::string xinput_new_press(bool reset) {
    static XInputPad prev[4];
    std::string hit;
    for (DWORD u = 0; u < 4; u++) {
        XInputPad p = {};
        if (!read_xinput(u, &p)) continue;
        if (!reset && hit.empty()) {
            WORD down = p.buttons & ~prev[u].buttons;
            for (const PadButton& b : kPadButtons)
                if (b.xinput && (down & b.xinput)) { hit = b.sdl; break; }
            if (hit.empty() && p.lt > 128 && prev[u].lt <= 128) hit = "lefttrigger";
            if (hit.empty() && p.rt > 128 && prev[u].rt <= 128) hit = "righttrigger";
        }
        prev[u] = p;
    }
    return hit;
}

int g_cap_row = -1;   /* the cell waiting for a press */
bool g_cap_pad;
double g_cap_t0;

void page_controls(float w) {
    section("BUTTONS");
    note("Click a box, then press the key or the controller button you want (Escape cancels). Xbox-style controllers "
         "are read here; for others pick the button from the list (\xE2\x96\xBE). Used the next time the game starts.");
    ImGui::Spacing();
    /* a cell waiting for a press */
    if (g_cap_row >= 0) {
        bool done = false;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::GetTime() - g_cap_t0 > 8) done = true;
        else if (!g_cap_pad) {
            for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !done; k++)
                if (ImGui::IsKeyPressed((ImGuiKey)k, false)) {
                    std::string n = sdl_key_name((ImGuiKey)k);
                    if (!n.empty()) {
                        g_key[g_cap_row] = n;
                        g_ctl_dirty = done = true;
                    }
                }
        } else {
            std::string b = xinput_new_press(false);
            if (!b.empty()) {
                g_pad[g_cap_row] = b;
                g_ctl_dirty = done = true;
            }
        }
        if (done) g_cap_row = -1;
    }
    float colw = std::min(220 * g_dpi, (w - 150 * g_dpi) / 2);
    auto dup = [](const std::string* arr, int row) {
        if (arr[row].empty() || arr[row] == "none") return false;
        for (int j = 0; j < kNBinds; j++)
            if (j != row && arr[j] == arr[row]) return true;
        return false;
    };
    if (ImGui::BeginTable("binds", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 130 * g_dpi);
        ImGui::TableSetupColumn("Keyboard", ImGuiTableColumnFlags_WidthFixed, colw);
        ImGui::TableSetupColumn("Controller", ImGuiTableColumnFlags_WidthFixed, colw);
        ImGui::TableHeadersRow();
        for (int i = 0; i < kNBinds; i++) {
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(kBinds[i].label);
            for (int col = 0; col < 2; col++) {
                ImGui::TableNextColumn();
                bool pad = col == 1;
                if (pad && !kBinds[i].pad) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(kDim, "%s", !strcmp(kBinds[i].id, "CHAT") ? "—" : i >= 16 ? "right stick" : "left stick");
                    continue;
                }
                ImGui::PushID(col);
                bool waiting = g_cap_row == i && g_cap_pad == pad;
                const std::string& v = pad ? g_pad[i] : g_key[i];
                std::string shown = waiting ? (pad ? "press a button..." : "press a key...")
                                            : pad ? pad_shown(v) : (v == "Return" ? std::string("Enter") : v);
                bool clash = !waiting && dup(pad ? g_pad : g_key, i);
                if (clash) ImGui::PushStyleColor(ImGuiCol_Text, kRed);
                if (ImGui::Button(shown.c_str(), ImVec2(colw - (pad ? 34 * g_dpi : 0), 0))) {
                    g_cap_row = waiting ? -1 : i;
                    g_cap_pad = pad;
                    g_cap_t0 = ImGui::GetTime();
                    if (pad) xinput_new_press(true);
                }
                if (clash) {
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Also used by another button.");
                }
                if (pad) {
                    ImGui::SameLine(0, 4 * g_dpi);
                    if (ImGui::Button("\xE2\x96\xBE", ImVec2(30 * g_dpi, 0))) ImGui::OpenPopup("list");
                    if (ImGui::BeginPopup("list")) {
                        for (const PadButton& b : kPadButtons)
                            if (ImGui::Selectable(b.shown, g_pad[i] == b.sdl)) {
                                g_pad[i] = b.sdl;
                                g_ctl_dirty = true;
                            }
                        ImGui::EndPopup();
                    }
                }
                ImGui::PopID();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    if (ImGui::Button("Reset to the defaults")) {
        controls_defaults();
        g_ctl_dirty = true;
    }
    ImGui::Spacing();
    section("BACKGROUND");
    bool bg = g_set.pad_background != 0;
    if (ImGui::Checkbox("Controllers work in the background", &bg)) { g_set.pad_background = bg; g_set_dirty = true; }
    note("Controllers keep playing while another window has focus (a second screen, a chat window).");
    ImGui::Spacing();
    section("ALWAYS");
    note("F1 held (or the controller's Back held) = the in-game settings menu; in it arrows / WASD move, Enter / J choose, "
         "Escape / K go back, Q / E switch tabs. F11 = fullscreen. Controller sticks stay the sticks. Controllers 2 to 4 "
         "use the same map as player 1.");
}

std::string g_version;
/* the update check: the newer release once known (tag "" = none, or not checked), with its notes and the
 * download address of this zip's flavour (PC, Switch or Android); the Update page downloads and unpacks it */
std::mutex g_update_mx;
std::string g_update_tag, g_update_notes, g_update_url, g_update_sha;
std::atomic<bool> g_update_done{true};  /* no check running (SR_LAUNCHER_SHOT waits for it) */
std::string update_tag() {
    std::lock_guard<std::mutex> lk(g_update_mx);
    return g_update_tag;
}
const char* zip_flavour() { return g_mode == M_PS5 ? "PS5" : g_mode == M_SWITCH2 ? "Switch2" : switch_installer() ? "Switch" : g_mode == M_ANDROID ? "Android" : "PC"; }
void start_update_check() {
    /* off with update_check=0 in saves\settings.ini (the game's F1 > About), and for builds without a release tag;
     * SR_LAUNCHER_FAKE_VERSION (testing) pretends to be that version */
    if (const char* fv = getenv("SR_LAUNCHER_FAKE_VERSION")) g_version = fv;
    std::string ini = read_text(path(L"saves\\settings.ini"));
    int v[3];
    if (ini.find("update_check=0") != std::string::npos || !update_parse_version(g_version.c_str(), v)) return;
    if (getenv("RECOMPLAUNCHER")) return;  /* started by RecompLauncher: it installs the updates (no Update page) */
    g_update_done = false;
    std::thread([]() {
        char fmt[64];
        snprintf(fmt, sizeof fmt, "SonicRiders-%s-Setup-%%s.zip", zip_flavour());
        UpdateInfo info;
        if (update_fetch_info_ex(&info, fmt, 1) == 0 && update_is_newer(info.tag, g_version.c_str())) {
            std::lock_guard<std::mutex> lk(g_update_mx);
            g_update_tag = info.tag;
            g_update_notes = info.notes ? info.notes : "";
            if (const char* nf = getenv("SR_LAUNCHER_NOTES")) g_update_notes = read_text(widen(nf));  /* testing */
            g_update_url = info.zip_url;
            g_update_sha = info.zip_sha256;
        }
        free(info.notes);
        g_update_done = true;
    }).detach();
}
void open_update_page() { ShellExecuteA(nullptr, "open", UPDATE_PAGE, nullptr, nullptr, SW_SHOWNORMAL); }

/* ---- the release notes on the Update page: GitHub markdown as headings, bullets, text, clickable links and
 * pictures (downloaded once per start into %TEMP%; JPEG/PNG through WIC, SVG charts through Direct2D) */
struct NoteBlock {
    enum Kind { TEXT, HEADING, BULLET, QUOTE, PICTURE, GAP } kind = TEXT;
    int level = 0;
    std::string text, link;  /* link: the first [text](url) of the line; PICTURE: url in link, alt in text */
};
struct NotePicture {
    std::atomic<int> state{0};  /* 0 not started, 1 loading, 2 pixels ready, 3 texture, 4 failed */
    Pixels px;
    Tex tex;
};
std::map<std::string, std::shared_ptr<NotePicture>> g_note_pics;  /* main thread only */
std::string g_notes_parsed_from;
std::vector<NoteBlock> g_note_blocks;

/* one line of markdown as display text: no ** __ backticks, [text](url) -> text (the first url in *link),
 * HTML tags dropped, invisible emoji joiners dropped (no font draws them alone) */
std::string note_inline(const std::string& in, std::string* link) {
    std::string o;
    for (size_t i = 0; i < in.size();) {
        if (in.compare(i, 2, "**") == 0 || in.compare(i, 2, "__") == 0) { i += 2; continue; }
        if (in[i] == '`') { i++; continue; }
        if (in[i] == '*' && ((i + 1 < in.size() && in[i + 1] != ' ') || (i > 0 && in[i - 1] != ' '))) {
            i++;  /* *italic* */
            continue;
        }
        if (in[i] == '[') {
            size_t c = in.find(']', i);
            if (c != std::string::npos && c + 1 < in.size() && in[c + 1] == '(') {
                size_t e = in.find(')', c);
                if (e != std::string::npos) {
                    if (link && link->empty()) *link = in.substr(c + 2, e - c - 2);
                    o += note_inline(in.substr(i + 1, c - i - 1), nullptr);
                    i = e + 1;
                    continue;
                }
            }
        }
        if (in[i] == '<' && i + 1 < in.size() && (in[i + 1] == '/' || isalpha((unsigned char)in[i + 1]))) {
            size_t e = in.find('>', i);
            if (e != std::string::npos) { i = e + 1; continue; }
        }
        int n;
        unsigned cp = update_utf8(in.c_str() + i, &n);
        if (update_is_emoji_joiner(cp)) { i += n; continue; }
        o.append(in, i, n);
        i += n;
    }
    return o;
}

/* the value of an HTML attribute (name="...") in a tag */
std::string html_attr(const std::string& tag, const char* name) {
    std::string pat = std::string(name) + "=\"";
    for (size_t a = tag.find(pat); a != std::string::npos; a = tag.find(pat, a + 1))
        if (a > 0 && (tag[a - 1] == ' ' || tag[a - 1] == '\t')) {
            size_t b = tag.find('"', a + pat.size());
            if (b != std::string::npos) return tag.substr(a + pat.size(), b - a - pat.size());
        }
    return "";
}

std::vector<NoteBlock> parse_notes(const std::string& md) {
    std::vector<NoteBlock> out;
    auto add_text = [&](NoteBlock::Kind k, int level, const std::string& raw) {
        NoteBlock b;
        b.kind = k;
        b.level = level;
        b.text = note_inline(raw, &b.link);
        size_t s = b.text.find_first_not_of(' ');
        b.text = s == std::string::npos ? "" : b.text.substr(s);
        if (!b.text.empty()) out.push_back(b);
    };
    size_t pos = 0;
    while (pos <= md.size()) {
        size_t nl = md.find('\n', pos);
        std::string line = md.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? md.size() + 1 : nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t lead = line.find_first_not_of(" \t");
        if (lead == std::string::npos) {
            if (!out.empty() && out.back().kind != NoteBlock::GAP) out.push_back(NoteBlock{NoteBlock::GAP});
            continue;
        }
        line = line.substr(lead);
        /* pictures first: ![alt](url) and <img src="..." alt="...">; any text around them stays a text line */
        bool had_pic = false;
        for (;;) {
            size_t a = line.find("![");
            size_t h = line.find("<img");
            size_t at = std::min(a, h);
            if (at == std::string::npos) break;
            NoteBlock p;
            p.kind = NoteBlock::PICTURE;
            size_t end;
            if (at == a) {
                size_t c = line.find("](", a);
                size_t e = c == std::string::npos ? c : line.find(')', c);
                if (e == std::string::npos) break;
                p.text = line.substr(a + 2, c - a - 2);
                p.link = line.substr(c + 2, e - c - 2);
                end = e + 1;
            } else {
                size_t e = line.find('>', h);
                if (e == std::string::npos) break;
                std::string tag = line.substr(h, e - h);
                p.link = html_attr(tag, "src");
                p.text = html_attr(tag, "alt");
                end = e + 1;
            }
            std::string before = line.substr(0, at);
            if (before.find_first_not_of(" \t") != std::string::npos) add_text(NoteBlock::TEXT, 0, before);
            if (!p.link.empty()) out.push_back(p);
            line = line.substr(end);
            had_pic = true;
        }
        if (had_pic) {
            if (line.find_first_not_of(" \t") != std::string::npos) add_text(NoteBlock::TEXT, 0, line);
            continue;
        }
        size_t hashes = line.find_first_not_of('#');
        if (hashes > 0 && hashes != std::string::npos && line[hashes] == ' ') {
            add_text(NoteBlock::HEADING, (int)hashes, line.substr(hashes + 1));
        } else if ((line[0] == '-' || line[0] == '*' || line[0] == '+') && line.size() > 1 && line[1] == ' ') {
            add_text(NoteBlock::BULLET, lead >= 2 ? 1 : 0, line.substr(2));
        } else if (line[0] == '>') {
            add_text(NoteBlock::QUOTE, 0, line.substr(line.size() > 1 && line[1] == ' ' ? 2 : 1));
        } else if (line.find_first_not_of("-*_ ") == std::string::npos) {
            if (!out.empty() && out.back().kind != NoteBlock::GAP) out.push_back(NoteBlock{NoteBlock::GAP});
        } else {
            add_text(NoteBlock::TEXT, 0, line);
        }
    }
    while (!out.empty() && out.back().kind == NoteBlock::GAP) out.pop_back();
    return out;
}

/* starts the download + decode of a picture on a helper thread (once per address) */
std::shared_ptr<NotePicture> note_picture(const std::string& url) {
    auto& p = g_note_pics[url];
    if (!p) {
        p = std::make_shared<NotePicture>();
        if (url.compare(0, 8, "https://") != 0) {
            p->state = 4;
            return p;
        }
        p->state = 1;
        static int counter;
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::string lower = url;
        for (char& c : lower) c = (char)tolower((unsigned char)c);
        size_t q = lower.find_first_of("?#");
        if (q != std::string::npos) lower.resize(q);
        bool svg = lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".svg") == 0;
        std::wstring file = std::wstring(tmp) + L"SonicRidersLauncher-note-" + std::to_wstring(GetCurrentProcessId()) +
                            L"-" + std::to_wstring(++counter) + (svg ? L".svg" : L".img");
        std::shared_ptr<NotePicture> keep = p;
        std::thread([keep, url, file, svg]() {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            volatile long long got = 0, total = 0;
            volatile int cancel = 0;
            bool ok = update_download(url.c_str(), file.c_str(), &got, &total, &cancel) == 0 &&
                      (svg ? decode_svg(file, keep->px) : decode_picture(file, keep->px));
            DeleteFileW(file.c_str());
            keep->state = ok ? 2 : 4;
            CoUninitialize();
        }).detach();
    }
    return p;
}

bool notes_pictures_loading() {
    for (auto& kv : g_note_pics)
        if (kv.second->state == 1 || kv.second->state == 2) return true;
    return false;
}

void open_link(const std::string& url) {
    if (url.compare(0, 8, "https://") == 0) ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

/* a wrapped text line that opens its link when clicked */
void note_text_item(const NoteBlock& b) {
    if (!b.link.empty()) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.75f, 1.0f, 1.0f));
    ImGui::TextWrapped("%s", b.text.c_str());
    if (!b.link.empty()) {
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::SetTooltip("%s", b.link.c_str());
        }
        if (ImGui::IsItemClicked()) open_link(b.link);
    }
}

void render_notes(const std::string& md, float width) {
    if (md != g_notes_parsed_from) {
        g_notes_parsed_from = md;
        g_note_blocks = parse_notes(md);
    }
    if (g_note_blocks.empty()) {
        ImGui::TextDisabled("(no release notes)");
        return;
    }
    for (const NoteBlock& b : g_note_blocks) {
        switch (b.kind) {
        case NoteBlock::GAP: ImGui::Dummy(ImVec2(1, ImGui::GetFontSize() * 0.4f)); break;
        case NoteBlock::HEADING: {
            float scale = b.level <= 1 ? 1.4f : b.level == 2 ? 1.2f : 1.05f;
            ImGui::PushFont(g_font_bold, kSize * g_dpi * scale);
            ImGui::PushStyleColor(ImGuiCol_Text, b.link.empty() ? kGoldV : ImVec4(0.55f, 0.75f, 1.0f, 1.0f));
            ImGui::TextWrapped("%s", b.text.c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
            if (!b.link.empty()) {
                if (ImGui::IsItemHovered()) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetTooltip("%s", b.link.c_str());
                }
                if (ImGui::IsItemClicked()) open_link(b.link);
            }
            break;
        }
        case NoteBlock::BULLET:
            if (b.level) ImGui::Indent();
            ImGui::Bullet();
            ImGui::SameLine();
            note_text_item(b);
            if (b.level) ImGui::Unindent();
            break;
        case NoteBlock::QUOTE:
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, kDim);
            ImGui::TextWrapped("%s", b.text.c_str());
            ImGui::PopStyleColor();
            ImGui::Unindent();
            break;
        case NoteBlock::PICTURE: {
            std::shared_ptr<NotePicture> p = note_picture(b.link);
            if (p->state == 2) {
                p->tex = make_texture(p->px);
                p->px = Pixels();
                p->state = p->tex.srv ? 3 : 4;
            }
            if (p->state == 3) {
                float avail = std::max(ImGui::GetContentRegionAvail().x, 50.0f);
                float w = std::min(avail, (float)p->tex.w * g_dpi);
                ImGui::Image((ImTextureID)(intptr_t)p->tex.srv, ImVec2(w, w * p->tex.h / p->tex.w));
                if (!b.text.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", b.text.c_str());
            } else {
                ImGui::TextDisabled(p->state == 4 ? "[picture: %s]" : "(loading picture: %s)",
                                    b.text.empty() ? "no description" : b.text.c_str());
            }
            break;
        }
        default: note_text_item(b); break;
        }
    }
    (void)width;
}

/* download -> unpack over this folder (build\update\apply.ps1: the zip holds only the port's own files, so the
 * disc image, saves, mods and builds stay) -> restart. The running exe is renamed to .old first (a running exe
 * cannot be overwritten, but can be renamed); the next start deletes it. After a PC update the game must be
 * rebuilt from the new source: build\launcher\rebuild_after_update marks that for the Play page. */
enum { UPD_IDLE, UPD_DOWNLOADING, UPD_UNPACKING, UPD_DONE, UPD_FAILED };
std::atomic<int> g_upd_state{UPD_IDLE};
volatile long long g_upd_got, g_upd_total;
volatile int g_upd_cancel;
std::string g_upd_error;  /* set before g_upd_state becomes UPD_FAILED */
Child g_upd_child;
std::atomic<bool> g_auto_running{false};  /* this update started by itself */
bool g_then_play = false;                 /* the game asked for it at its start: play again when done */
bool g_then_close = false;                /* the player had closed the game: finish minimized, then close this window too */
int g_in_game_end = 0;                    /* 1: it is done, 2: it did not work out */
bool g_going_back = false;                /* kBackScript runs */
std::wstring self_exe() {
    wchar_t me[MAX_PATH];
    GetModuleFileNameW(nullptr, me, MAX_PATH);
    return me;
}
const char* kApplyScript =
    "param([string]$Zip, [string]$Root, [string]$Exe)\r\n"
    "$ErrorActionPreference = 'Stop'\r\n"
    "$tmp = Join-Path $Root 'build\\update\\unpacked'\r\n"
    "if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }\r\n"
    "Write-Output 'Unpacking the update...'\r\n"
    "Expand-Archive -LiteralPath $Zip -DestinationPath $tmp -Force\r\n"
    "$top = Get-ChildItem -LiteralPath $tmp -Directory | Select-Object -First 1\r\n"
    "if (-not $top -or -not (Test-Path -LiteralPath (Join-Path $top.FullName 'setup\\setup.ps1'))) { throw 'The download is not a release zip.' }\r\n"
    /* what this version replaces is kept (build\\update\\previous), so a bad update can be taken back as a whole (kBackScript) */
    "Write-Output 'Keeping the version you have...'\r\n"
    "$prev = Join-Path $Root 'build\\update\\previous'\r\n"
    "if (Test-Path -LiteralPath $prev) { Remove-Item -LiteralPath $prev -Recurse -Force }\r\n"
    "New-Item -ItemType Directory -Force (Join-Path $prev 'files') | Out-Null\r\n"
    "New-Item -ItemType Directory -Force (Join-Path $prev 'built') | Out-Null\r\n"
    "$cut = $top.FullName.Length + 1\r\n"
    "$added = New-Object System.Collections.Generic.List[string]\r\n"
    "foreach ($f in [IO.Directory]::GetFiles($top.FullName, '*', 'AllDirectories')) {\r\n"
    "  $rel = $f.Substring($cut); $have = Join-Path $Root $rel\r\n"
    "  if (-not [IO.File]::Exists($have)) { $added.Add($rel); continue }\r\n"
    "  $same = (New-Object IO.FileInfo $f).Length -eq (New-Object IO.FileInfo $have).Length\r\n"
    "  if ($same) { $same = [Linq.Enumerable]::SequenceEqual([IO.File]::ReadAllBytes($f), [IO.File]::ReadAllBytes($have)) }\r\n"
    "  if (-not $same) { $to = Join-Path $prev ('files\\' + $rel); [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($to)) | Out-Null; [IO.File]::Copy($have, $to, $true) }\r\n"
    "}\r\n"
    "[IO.File]::WriteAllLines((Join-Path $prev 'added.txt'), $added)\r\n"
    "foreach ($n in 'sonicriders.exe','SDL2.dll') { $b = Join-Path $Root ('build\\host-mingw\\' + $n); if (Test-Path -LiteralPath $b) { Copy-Item -LiteralPath $b -Destination (Join-Path $prev 'built') } }\r\n"
    "$old = $Exe + '.old'\r\n"
    "if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force }\r\n"
    "Move-Item -LiteralPath $Exe -Destination $old\r\n"
    "Write-Output 'Copying the new files...'\r\n"
    "& robocopy $top.FullName $Root /E /IS /IT /IM /R:2 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null\r\n"
    "if ($LASTEXITCODE -ge 8) { Move-Item -LiteralPath $old -Destination $Exe -Force; throw \"Copying failed (robocopy $LASTEXITCODE).\" }\r\n"
    "if (-not (Test-Path -LiteralPath $Exe)) { Move-Item -LiteralPath $old -Destination $Exe -Force }\r\n"
    "Remove-Item -LiteralPath $tmp -Recurse -Force\r\n"
    "Remove-Item -LiteralPath $Zip -Force\r\n"
    "Write-Output 'Updated.'\r\n";

/* back to the version before the last update: its files, its finished game, and without the files the update brought */
const char* kBackScript =
    "param([string]$Root, [string]$Exe)\r\n"
    "$ErrorActionPreference = 'Stop'\r\n"
    "$prev = Join-Path $Root 'build\\update\\previous'\r\n"
    "if (-not (Test-Path -LiteralPath (Join-Path $prev 'files\\VERSION'))) { throw 'The version before is not kept here.' }\r\n"
    "Write-Output 'Going back to the version before...'\r\n"
    "$name = [IO.Path]::GetFileName($Exe)\r\n"
    "if (Test-Path -LiteralPath (Join-Path $prev ('files\\' + $name))) {\r\n"
    "  $old = $Exe + '.old'\r\n"
    "  if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force }\r\n"
    "  Move-Item -LiteralPath $Exe -Destination $old\r\n"
    "}\r\n"
    "& robocopy (Join-Path $prev 'files') $Root /E /IS /IT /IM /R:2 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null\r\n"
    "if ($LASTEXITCODE -ge 8) { throw \"Copying failed (robocopy $LASTEXITCODE).\" }\r\n"
    "foreach ($rel in [IO.File]::ReadAllLines((Join-Path $prev 'added.txt'))) { if ($rel) { $p = Join-Path $Root $rel; if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force } } }\r\n"
    "foreach ($f in Get-ChildItem -LiteralPath (Join-Path $prev 'built') -File) {\r\n"
    "  $to = Join-Path $Root ('build\\host-mingw\\' + $f.Name)\r\n"
    "  if ((Test-Path -LiteralPath $to) -and (Get-FileHash -LiteralPath $to).Hash -eq (Get-FileHash -LiteralPath $f.FullName).Hash) { continue }\r\n"
    "  Copy-Item -LiteralPath $f.FullName -Destination $to -Force\r\n"
    "}\r\n"
    "Remove-Item -LiteralPath $prev -Recurse -Force\r\n"
    "Write-Output 'The version before is back.'\r\n";

/* SHA-256 of a file as hex, "" if it cannot be read */
std::string file_sha256(const std::wstring& file) {
    std::string hex;
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return hex;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<unsigned char> buf(1 << 20);
        unsigned char d[32];
        size_t n;
        bool ok = true;
        while ((n = fread(buf.data(), 1, buf.size(), f)) > 0) ok = ok && BCryptHashData(h, buf.data(), (ULONG)n, 0) == 0;
        if (ok && !ferror(f) && BCryptFinishHash(h, d, sizeof d, 0) == 0)
            for (unsigned char c : d) { char b[3]; snprintf(b, sizeof b, "%02x", c); hex += b; }
    }
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    fclose(f);
    return hex;
}

void start_update_download() {
    std::string url, sha;
    {
        std::lock_guard<std::mutex> lk(g_update_mx);
        url = g_update_url;
        sha = g_update_sha;
    }
    if (url.empty()) return;
    CreateDirectoryW(path(L"build").c_str(), nullptr);
    CreateDirectoryW(path(L"build\\update").c_str(), nullptr);
    g_upd_got = g_upd_total = 0;
    g_upd_cancel = 0;
    g_upd_state = UPD_DOWNLOADING;
    std::thread([url, sha]() {
        std::wstring zip = path(L"build\\update\\update.zip");
        if (update_download(url.c_str(), zip.c_str(), &g_upd_got, &g_upd_total, &g_upd_cancel)) {
            g_upd_error = g_upd_cancel ? "Download cancelled." : "The download failed (no internet, or GitHub did not answer).";
            g_upd_state = UPD_FAILED;
            return;
        }
        if (sha.empty() ? g_auto_running.load() : file_sha256(zip) != sha) {  /* by itself only with GitHub's checksum */
            DeleteFileW(zip.c_str());
            g_upd_error = sha.empty() ? "GitHub gave no checksum for this download, so it is not installed by itself."
                                      : "The download is damaged (its checksum is wrong). Nothing was changed.";
            g_upd_state = UPD_FAILED;
            return;
        }
        std::wstring ps1 = path(L"build\\update\\apply.ps1");
        write_text(ps1, kApplyScript);
        {
            std::lock_guard<std::mutex> lk(g_log_mx);
            g_log.clear();
        }
        std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\" -Zip \"" + zip +
                           L"\" -Root \"" + g_root + L"\" -Exe \"" + self_exe() + L"\"";
        g_upd_state = UPD_UNPACKING;
        if (!start_child(g_upd_child, cmd, {}, true, true, setup_sink)) {
            g_upd_error = "Could not start PowerShell to unpack the update.";
            g_upd_state = UPD_FAILED;
        }
    }).detach();
}

void restart_self(bool after_update = false);
/* every frame: the unpacking step's end */
void poll_update() {
    if (g_upd_state != UPD_UNPACKING || !g_upd_child.proc || !g_upd_child.done) return;
    if (g_going_back) {
        if (g_upd_child.exit_code == 0) {
            DeleteFileW(path(L"build\\launcher\\rebuild_after_update").c_str());
            g_upd_state = UPD_DONE;
            restart_self();
        } else {
            g_going_back = false;
            g_upd_error = "Could not go back to the version before.";
            g_upd_state = UPD_FAILED;
        }
        return;
    }
    if (g_upd_child.exit_code == 0) {
        if (g_mode == M_LAUNCHER) {
            CreateDirectoryW(path(L"build\\launcher").c_str(), nullptr);
            write_text(path(L"build\\launcher\\rebuild_after_update"), update_tag() + "\n");
        }
        g_upd_state = UPD_DONE;
        if (!getenv("SR_LAUNCHER_UPDATE_TEST")) restart_self(true);  /* one press: download, restart, rebuild */
    } else {
        std::lock_guard<std::mutex> lk(g_log_mx);
        g_upd_error = "Unpacking the update failed";
        for (auto it = g_log.rbegin(); it != g_log.rend(); ++it)
            if (!it->empty()) { g_upd_error += ": " + *it; break; }
        g_upd_state = UPD_FAILED;
    }
}

void restart_self(bool after_update) {
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi = {};
    std::wstring cl = L"\"" + self_exe() + L"\"";
    if (after_update) cl += L" --after-update";
    if (g_auto_running) cl += L" --by-itself";
    if (g_then_play) cl += L" --then-play";
    if (g_then_close) cl += L" --then-close";
    if (g_in_game) cl += L" --in-game";
    cl += L" --again";
    if (g_going_back) cl += L" --went-back";
    if (CreateProcessW(nullptr, &cl[0], nullptr, nullptr, FALSE, 0, nullptr, g_root.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    PostQuitMessage(0);
}

/* ---- updates by themselves (the user, 2026-12-30: "Fully automatic") ----
 * When this window opens, or a game started from its own shortcut hands over (runtime/src/update_check.c: --auto-update --wait <pid>
 * [--then-play]): a published version newer than this one is downloaded, checked, put in place and built, then the game starts again if it had
 * been asked for. build\update\tried.txt names the version tried last: one that failed is not tried again by itself, only with UPDATE NOW.
 * A build that fails, or "Go back" on the About page, brings the whole version before back. Off: auto_update=0 (F1 > About, or here). */
std::wstring tried_file() { return path(L"build\\update\\tried.txt"); }
bool ini_off(const char* key) {
    std::string k = std::string(key) + "=0";
    for (const std::string& l : split_lines(read_text(path(L"saves\\settings.ini")))) if (l == k) return true;
    return false;
}
bool g_was_by_itself = false; /* --by-itself: the restart after an update that started by itself */
bool can_go_back() { return exists(path(L"build\\update\\previous\\files\\VERSION")); }
void start_going_back() {
    std::wstring ps1 = path(L"build\\update\\back.ps1");
    write_text(ps1, kBackScript);
    std::string now = g_version.substr(0, g_version.find(' '));
    write_text(tried_file(), now + "\n0\n");  /* not this one again by itself */
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + ps1 + L"\" -Root \"" + g_root + L"\" -Exe \"" + self_exe() + L"\"";
    g_going_back = true;
    g_upd_state = UPD_UNPACKING;
    if (!start_child(g_upd_child, cmd, {}, true, true, setup_sink)) {
        g_going_back = false;
        g_upd_error = "Could not start PowerShell.";
        g_upd_state = UPD_FAILED;
    }
}
/* the game the player wanted when the update came: start it and leave */
void play_and_leave() {
    g_then_play = false;
    static Child game;
    if (g_ready.built && g_ready.disc &&
        start_child(game, L"\"" + path(L"build\\host-mingw\\sonicriders.exe") + L"\"", {{L"SR_FROM_LAUNCHER", L"1"}}, false, false, nullptr)) {
        if (game.reader.joinable()) game.reader.detach();
        PostQuitMessage(0);
    }
}
bool other_work() { return child_running(g_setup) || child_running(g_game) || child_running(g_zg) || music_busy(); }
/* The game that shows the progress is running, so its files cannot be written, but they can be renamed: it goes on from the renamed ones, and
 * copies in their place are free for the new version. The renamed ones go at the launcher's next start (forget_old_files). */
void free_game_files() {
    for (const wchar_t* n : {L"sonicriders.exe", L"SDL2.dll"}) {
        const std::wstring f = path((std::wstring(L"build\\host-mingw\\") + n).c_str());
        if (!exists(f)) continue;
        for (int i = 0; i < 9; i++) {
            const std::wstring old = f + L".old" + std::to_wstring(i);
            DeleteFileW(old.c_str());
            if (!MoveFileExW(f.c_str(), old.c_str(), 0)) continue;
            if (!CopyFileW(old.c_str(), f.c_str(), TRUE)) MoveFileExW(old.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING);
            break;
        }
    }
}
void forget_old_files() {
    for (const wchar_t* n : {L"sonicriders.exe", L"SDL2.dll"})
        for (int i = 0; i < 9; i++) DeleteFileW((path((std::wstring(L"build\\host-mingw\\") + n).c_str()) + L".old" + std::to_wstring(i)).c_str());  /* one in use stays */
}
/* build\update\progress.txt for the game: <count, so it sees this is alive> <D download, bytes | I putting in place | B building, steps | Y done | N not> a b */
void in_game_report() {
    static DWORD last;
    static unsigned count = GetTickCount();
    if (!(g_in_game || g_then_close) || (GetTickCount() - last < 100 && !g_in_game_end)) return;
    last = GetTickCount();
    char b[96], what = 'I';
    long long x = 0, y = 0;
    if (g_in_game_end) what = g_in_game_end == 1 ? 'Y' : 'N';
    else if (g_upd_state == UPD_DOWNLOADING) { what = 'D'; x = g_upd_got; y = g_upd_total; }
    else if (g_install == INST_RUNNING) { what = 'B'; x = g_built_now; y = g_built_all; }
    snprintf(b, sizeof b, "%u %c %lld %lld\n", ++count, what, x, y);
    const std::wstring f = path(L"build\\update\\progress.txt"), t = f + L".new";
    CreateDirectoryW(path(L"build\\update").c_str(), nullptr);
    write_text(t, b);
    MoveFileExW(t.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING);
}
/* the game's logo screen goes away (or the new version starts), and this program with it */
void in_game_finish(bool ok) {
    g_in_game_end = ok ? 1 : 2;
    in_game_report();
    PostQuitMessage(0);
}
/* a copy of the game started elsewhere is still open: its file cannot be replaced */
bool game_file_in_use() {
    if (installer() || g_in_game) return false;  /* free_game_files */
    HANDLE h = CreateFileW(path(L"build\\host-mingw\\sonicriders.exe").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return false; }
    return GetLastError() == ERROR_SHARING_VIOLATION || GetLastError() == ERROR_USER_MAPPED_FILE || GetLastError() == ERROR_ACCESS_DENIED;
}
void auto_update_tick() {
    static bool looked;
    static bool leaving;
    if (leaving || game_closing()) return;
    /* an update that started by itself ended badly: the build failed, or the download */
    if (g_was_by_itself && !installer() && g_install == INST_FAILED && g_upd_state == UPD_IDLE) {
        g_was_by_itself = false;
        if (can_go_back()) { start_going_back(); return; }
        /* nothing kept to go back to (a zip unpacked by hand): the finished game is still the old one, which plays */
        CreateDirectoryW(path(L"build\\update").c_str(), nullptr);
        write_text(tried_file(), g_version.substr(0, g_version.find(' ')) + "\n0\n");
        looked = true;
        if (g_in_game) { leaving = true; in_game_finish(false); }
        else if (g_then_play) play_and_leave();
        return;
    }
    if (g_auto_running && g_upd_state == UPD_FAILED) {
        g_auto_running = false;
        g_status = g_upd_error;
        write_text(tried_file(), update_tag() + "\n" + std::to_string((long long)time(nullptr)) + "\nx\n");
        if (g_in_game || g_then_close) { leaving = true; in_game_finish(false); }
        else if (g_then_play) play_and_leave();
        return;
    }
    if (g_was_by_itself && g_install == INST_DONE && (g_then_play || g_then_close || g_in_game)) {
        if (g_in_game || g_then_close) { leaving = true; in_game_finish(true); }
        else play_and_leave();
        return;
    }
    if (looked || !g_update_done || g_after_update || g_install == INST_RUNNING || g_upd_state != UPD_IDLE) return;
    /* unpacked but not built yet (the PC was switched off meanwhile, or a zip unpacked over the old folder): finish it */
    if (!installer() && g_ready.stale && g_ready.disc && update_is_release(g_version.c_str()) && !ini_off("auto_update") && !ini_off("update_check") &&
        !getenv("RECOMPLAUNCHER") && !getenv("SR_LAUNCHER_SHOT") && !getenv("SR_LAUNCHER_TEST") && !getenv("SR_LAUNCHER_INSTALL") &&
        !update_tried_for_good(read_text(tried_file()).c_str(), g_version.substr(0, g_version.find(' ')).c_str()) && !other_work() && !game_file_in_use()) {
        if (!claim_work(0)) return;
        looked = g_after_update = g_was_by_itself = true;
        return;
    }
    const std::string tag = update_tag();
    std::string sha;
    const bool tried = update_tried(read_text(tried_file()).c_str(), tag.c_str(), (long long)time(nullptr));
    {
        std::lock_guard<std::mutex> lk(g_update_mx);
        sha = g_update_sha;
    }
    const bool done_before = installer() ? exists(path(L"build\\launcher\\last_install.txt")) : g_ready.built && g_ready.disc && !g_ready.stale;
    if (tag.empty() || sha.empty() || tried || !done_before || !update_is_release(g_version.c_str()) || ini_off("auto_update") ||
        getenv("SR_LAUNCHER_UPDATE_TEST") || getenv("SR_LAUNCHER_SHOT") || getenv("SR_LAUNCHER_TEST") || getenv("SR_LAUNCHER_INSTALL")) {
        looked = true;
        if (g_in_game) { leaving = true; in_game_finish(false); }
        else if (g_then_play) play_and_leave();
        else if (g_then_close) { leaving = true; PostQuitMessage(0); }
        return;
    }
    if (!claim_work(0)) return;  /* another window of this program is at it */
    if (other_work()) return;  /* after the race, the songs, the disc's racers */
    {
        static DWORD asked;  /* not ImGui's time: it stands still while the window is minimized */
        static bool said;
        if (asked && GetTickCount() - asked < 1000) return;
        if (game_file_in_use()) {
            asked = GetTickCount();
            said = true;
            g_status = "Close the game to install " + tag + ".";
            return;
        }
        if (said) g_status.clear();
    }
    looked = true;
    CreateDirectoryW(path(L"build\\update").c_str(), nullptr);
    {
        long long at = 0;
        int times = 0;
        const std::string t = read_text(tried_file());
        if (t.compare(0, tag.size() + 1, tag + "\n") == 0) sscanf(t.c_str() + tag.size(), "%lld %d", &at, &times);
        if (time(nullptr) - at > 24 * 3600) times = 0;
        write_text(tried_file(), tag + "\n" + std::to_string((long long)time(nullptr)) + "\n" + std::to_string(times + 1) + "\n");
    }
    g_auto_running = true;
    g_page = P_UPDATE;
    start_update_download();
}

void page_update(float w) {
    std::string tag, notes, url;
    {
        std::lock_guard<std::mutex> lk(g_update_mx);
        tag = g_update_tag;
        notes = g_update_notes;
        url = g_update_url;
    }
    if (tag.empty()) {
        section("UPDATES");
        ImGui::TextWrapped("You have the newest version (%s).", g_version.c_str());
        return;
    }
    char head[96];
    snprintf(head, sizeof head, "UPDATE AVAILABLE: %s", tag.c_str());
    section(head);
    ImGui::Text("You have %s.", g_version.c_str());
    ImGui::Spacing();
    float notes_h = std::max(ImGui::GetContentRegionAvail().y - 120 * g_dpi, 100.0f);
    ImGui::BeginChild("notes", ImVec2(w, notes_h), ImGuiChildFlags_Borders);
    ImGui::PushTextWrapPos(0.0f);
    render_notes(notes, w);
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::Spacing();
    int st = g_upd_state;
    bool busy = child_running(g_setup) || child_running(g_game);
    if (st == UPD_IDLE || st == UPD_FAILED) {
        ImGui::BeginDisabled(url.empty() || busy);
        if (big_button("UPDATE NOW", ImVec2(260 * g_dpi, 40 * g_dpi), true, !url.empty() && !busy))
            start_update_download();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Open the release page")) open_update_page();
        if (st == UPD_FAILED) ImGui::TextColored(kRed, "%s", g_upd_error.c_str());
        else if (busy) note("Close the game (or wait for the build) first.");
        else if (url.empty()) note("This release has no download for this version; use the release page.");
        else if (!ini_off("auto_update") && !installer()) note("New versions install by themselves. Press the button to try this one again.");
        else note(switch_installer()
                      ? "One press: downloads the new version (a few MB), restarts and rebuilds the game (usually under a "
                        "minute), then copies it to your SD card. Connect the SD card (card reader, or hekate: Tools > USB "
                        "Tools > SD Card) now or when asked. Your saves, settings and disc image stay."
                      : "One press: downloads the new version (a few MB), restarts and rebuilds the game (usually under a "
                        "minute). Your disc image, saves, mods and settings stay.");
    } else if (st == UPD_DOWNLOADING) {
        long long got = g_upd_got, total = g_upd_total;
        char lbl[64];
        snprintf(lbl, sizeof lbl, "%.1f / %.1f MB", got / 1048576.0, total / 1048576.0);
        ImGui::ProgressBar(total ? (float)got / (float)total : 0.0f, ImVec2(w * 0.6f, 0), lbl);
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) g_upd_cancel = 1;
    } else if (st == UPD_UNPACKING) {
        ImGui::ProgressBar(-1.0f * (float)ImGui::GetTime(), ImVec2(w * 0.6f, 0), "Unpacking...");
    } else {  /* UPD_DONE */
        ImGui::TextColored(kGreen, "Updated to %s.", tag.c_str());
        if (big_button("RESTART", ImVec2(200 * g_dpi, 40 * g_dpi), true, true)) restart_self(true);
        note("Restarting: the new version builds by itself (usually under a minute: only what changed is rebuilt).");
    }
}
void page_about(float w) {
    (void)w;
    section("SONIC RIDERS NATIVE PORT");
    ImGui::Text("Version: %s", g_version.empty() ? "development build" : g_version.c_str());
    std::string upd = update_tag();
    if (!upd.empty()) {
        ImGui::TextColored(kGoldV, "Update available: %s", upd.c_str());
        ImGui::SameLine();
        if (ImGui::Button("See what's new")) g_page = P_UPDATE;
    }
    ImGui::TextWrapped("A fan-made native port, built on your PC from your own disc. Not affiliated with SEGA or Nintendo. "
                       "This launcher contains no game code or data.");
    ImGui::Spacing();
    section("HELP");
    if (ImGui::Button("Project page")) ShellExecuteW(nullptr, L"open", L"https://github.com/teclilla18/sonic-riders-recomp", nullptr, nullptr, SW_SHOWNORMAL);
    ImGui::SameLine();
    if (ImGui::Button("Report a problem")) ShellExecuteW(nullptr, L"open", L"https://github.com/teclilla18/sonic-riders-recomp/issues", nullptr, nullptr, SW_SHOWNORMAL);
    ImGui::SameLine();
    if (ImGui::Button("Discord")) ShellExecuteW(nullptr, L"open", L"https://discord.gg/nUuvcCXcRj", nullptr, nullptr, SW_SHOWNORMAL);
    ImGui::SameLine();
    if (ImGui::Button("Open the game folder")) open_in_explorer(g_root);
    note("For a bug report, attach sonicriders.log from the game folder (or use F1 > About > Save a bug report in "
         "the game).");
    ImGui::Spacing();
    section("REBUILD");
    note("Builds the game again from the disc image in baserom\\ (after an update of the port).");
    ImGui::BeginDisabled(!g_ready.disc || child_running(g_setup) || child_running(g_game));
    if (ImGui::Button("Rebuild the game")) {
        g_page = P_PLAY;
        DeleteFileW(path(L"build\\launcher\\rebuild_after_update").c_str());
        start_install(g_ready.disc_path);
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    section("UPDATES");
    {
        bool on = !ini_off("auto_update");
        if (ImGui::Checkbox("Install updates by themselves", &on)) {
            auto& o = g_set.other;
            o.erase(std::remove_if(o.begin(), o.end(), [](const auto& kv) { return kv.first == "auto_update"; }), o.end());
            o.push_back({"auto_update", on ? "1" : "0"});
            settings_save();
        }
        note("A new version is downloaded, checked and built when you start the game or this window. Never during a race. Your disc image, saves, "
             "mods and settings stay.");
        if (can_go_back()) {
            std::string was = read_text(path(L"build\\update\\previous\\files\\VERSION"));
            was = was.substr(0, was.find_first_of(" \r\n"));
            ImGui::BeginDisabled(other_work() || g_upd_state != UPD_IDLE);
            if (ImGui::Button(("Go back to " + was).c_str())) start_going_back();
            ImGui::EndDisabled();
        }
    }
    ImGui::Spacing();
    section("LICENSES");
    note("Launcher: Dear ImGui (MIT). Fonts: Windows' Segoe UI.");
}

/* ---------------------------------------------------------------- the frame */

void play() {
    if (g_set_dirty) settings_save();
    if (g_mods_dirty) mods_save();
    if (g_ctl_dirty) controls_save();
    std::wstring cmd = L"\"" + path(L"build\\host-mingw\\sonicriders.exe") + L"\"";
    if (start_child(g_game, cmd, {{L"SR_FROM_LAUNCHER", L"1"}}, false, false, nullptr)) g_status = "Running";
    else g_status = "Could not start the game.";
}

/* ---------------------------------------------------------------- RecompLauncher's setup step (--prepare) */

/* One line for the program that started this one (it reads UTF-8), and nothing when nobody listens. */
void say(const std::string& s) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE) return;
    std::string line = s + "\n";
    DWORD n;
    WriteFile(h, line.data(), (DWORD)line.size(), &n, nullptr);
}
void say_progress(double part, const std::string& text) {
    char b[24];
    snprintf(b, sizeof b, "progress %.3f ", part);
    say(b + text);
}

int g_prep_step = 0;
std::string g_prep_error, g_prep_hint;

/* setup.ps1's output: its steps ("== 4/7  ...") and ninja's counter ("[12/345] ...") become progress lines */
void prepare_sink(const std::string& raw) {
    static const double at[] = {0, 0.01, 0.02, 0.03, 0.25, 0.28, 0.32, 0.97, 1};
    int wn = MultiByteToWideChar(CP_OEMCP, 0, raw.data(), (int)raw.size(), nullptr, 0);  /* PowerShell writes OEM letters */
    std::wstring w(wn, 0);
    MultiByteToWideChar(CP_OEMCP, 0, raw.data(), (int)raw.size(), &w[0], wn);
    std::string s = narrow(w);
    size_t from = s.find_first_not_of(' ');
    if (from == std::string::npos) return;
    const char* t = s.c_str() + from;
    int n, m, used = 0;
    if (sscanf(t, "== %d/7 %n", &n, &used) == 1 && used && n >= 1 && n <= 7) {
        g_prep_step = n;
        say_progress(at[n], t + used);
        return;
    }
    if (sscanf(t, "[%d/%d]", &n, &m) == 2 && m > 0) {
        if (g_prep_step == 6)
            say_progress(at[6] + (at[7] - at[6]) * std::min(n, m) / m,
                         "Building the game: " + std::to_string(n) + " of " + std::to_string(m));
        return;
    }
    if (!strncmp(t, "ERROR: ", 7)) g_prep_error = t + 7;
    else if (!g_prep_error.empty() && g_prep_hint.empty() && strncmp(t, "The full log", 12)) g_prep_hint = t;
    say(s);
}

/* The same PC setup as "Install and play", without a window. It runs again after every new version: a game that is
 * already this version is left alone, and without --iso the disc image kept in baserom\ is used. prepared.txt holds
 * the version of a finished build; it goes away before a build starts, so a cancelled one never looks finished. */
int prepare_game() {
    const wchar_t* data = _wgetenv(L"RECOMPLAUNCHER_DATA");
    std::wstring dir = data && *data ? std::wstring(data) : path(L"build"), mark = dir + L"\\prepared.txt";
    refresh_ready();
    if (g_ready.built && !g_ready.stale && !g_version.empty() && g_ready.disc && exists(path(L"build\\host-mingw\\SDL2.dll"))) {
        CreateDirectoryW(dir.c_str(), nullptr);
        write_text(mark, g_version + "\n");
        say("progress 1 Already built");
        return 0;
    }
    const bool picked = !g_disc_choice.empty();
    std::wstring disc = picked ? g_disc_choice : g_ready.disc_path;
    if (disc.empty()) {
        say("wrong-input game Pick your Sonic Riders (USA) disc image.");
        return 2;
    }
    DeleteFileW(mark.c_str());
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + path(L"setup\\setup.ps1") +
                       L"\" -Target pc -NoSd -Yes -DesktopShortcut no -Iso \"" + disc + L"\"";
    Child c;
    if (!start_child(c, cmd, {{L"SR_NOPAUSE", L"1"}}, true, true, prepare_sink)) {
        say("Windows PowerShell could not be started, and the setup needs it.");
        return 3;
    }
    c.reader.join();
    if (c.exit_code == 0) {
        CreateDirectoryW(dir.c_str(), nullptr);
        write_text(mark, g_version + "\n");
        say("progress 1 Ready to play");
        return 0;
    }
    bool rvz = g_prep_error.find("RVZ/WIA") != std::string::npos;
    const bool not_exact = g_prep_error.find("not an exact copy") != std::string::npos;  /* setup.ps1 $badDump */
    if (rvz) g_prep_error = "This image could not be converted: the file may be incomplete. Pick another copy, or a clean .iso.";
    if (picked && (g_prep_step == 1 || rvz || not_exact)) say("wrong-input game " + g_prep_error);
    if (!g_prep_error.empty()) say(g_prep_error);  /* the reason last: players see the last lines */
    if (!g_prep_hint.empty() && !rvz) say(g_prep_hint);
    return (int)c.exit_code;
}

void draw_ui(float W, float H) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float s = g_dpi;
    const auto layout = installer_layout::measure(W, H, s);
    float side = layout.side, banner = layout.banner, bar = layout.bar;
    const bool music_page = g_page == P_MUSIC && !installer();  /* the Custom Music page uses the banner's room too */
    if (music_page) banner = 0;

    /* sidebar */
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(side, H), kSide);
    dl->AddLine(ImVec2(side, 0), ImVec2(side, H), kLine);
    ImGui::SetCursorPos(ImVec2(0, 0));
    ImGui::BeginChild("navigation", ImVec2(side, H - 64 * s), ImGuiChildFlags_None);
    float sub_y = 84 * s;
    if (g_logo.srv && g_logo.w > 0) {
        /* the handmade logo, as wide as the sidebar allows; the subtitle goes under it */
        float lw = side - 24 * s, lh = lw * (float)g_logo.h / (float)g_logo.w;
        dl->AddImage((ImTextureID)(intptr_t)g_logo.srv, ImVec2(12 * s, 20 * s), ImVec2(12 * s + lw, 20 * s + lh));
        sub_y = 20 * s + lh + 4 * s;
    } else {
        ImGui::SetCursorPos(ImVec2(26 * s, 30 * s));
        ImGui::TextColored(kDim, "Sonic");
        ImGui::SetCursorPos(ImVec2(26 * s, 50 * s));
        ImGui::PushFont(g_font_title, kSizeLogo * g_dpi);
        ImGui::TextColored(kGoldV, "RIDERS");
        ImGui::PopFont();
    }
    ImGui::SetCursorPos(ImVec2(26 * s, sub_y));
    ImGui::PushFont(g_font_bold, kSize * g_dpi);
    ImGui::PushTextWrapPos(side - 18 * s);
    ImGui::TextColored(ImVec4(0.55f, 0.68f, 0.95f, 1), "%s",
                       g_mode == M_PS5 ? "PS5 installer" : g_mode == M_SWITCH2 ? "Switch 2 installer" : switch_installer() ? "Switch installer" : g_mode == M_ANDROID ? "Android installer" : "PC recompilation");
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    float y = 140 * s;
    for (int i = 0; i < P_COUNT; i++) {
        if (installer() && i != P_PLAY && i != P_MODS && i != P_ABOUT && i != P_UPDATE) continue;  /* Mods = Silver & Blaze there */
        if (i == P_UPDATE && update_tag().empty()) continue;
        ImGui::SetCursorPos(ImVec2(0, y));
        ImGui::PushID(i);
        bool sel = g_page == i;
        if (ImGui::InvisibleButton("nav", ImVec2(side - 1, 40 * s))) {
            g_page = i;
            if (i == P_MUSIC) g_mus_loaded = false;  /* mods may have been turned on or off, songs copied in by hand */
        }
        bool hov = ImGui::IsItemHovered();
        ImVec2 nav = ImGui::GetItemRectMin();
        ImDrawList* nav_dl = ImGui::GetWindowDrawList();
        if (sel || hov) nav_dl->AddRectFilled(nav, ImVec2(nav.x + side - 1, nav.y + 40 * s), sel ? IM_COL32(28, 33, 50, 255) : IM_COL32(22, 26, 40, 255));
        if (sel) nav_dl->AddRectFilled(nav, ImVec2(nav.x + 4 * s, nav.y + 40 * s), kGold);
        nav_dl->AddText(ImVec2(nav.x + 28 * s, nav.y + (40 * s - ImGui::GetFontSize()) / 2), sel ? IM_COL32(242, 190, 60, 255) : IM_COL32(215, 220, 232, 255),
                    installer() && i == P_PLAY ? "Install" : installer() && i == P_MODS ? "Silver & Blaze" : kPages[i]);
        ImGui::PopID();
        y += 40 * s;
    }
    /* call for Sonic Heroes alpha testers (the sister project), under the page list */
    y += 18 * s;
    ImGui::SetCursorPos(ImVec2(18 * s, y));
    ImGui::PushTextWrapPos(side - 18 * s);
    ImGui::TextColored(kGoldV, "Alpha testers needed:");
    ImGui::SetCursorPosX(18 * s);
    ImGui::TextColored(ImVec4(0.75f, 0.80f, 0.90f, 1), "the Sonic Heroes native port has its first alpha build.");
    ImGui::PopTextWrapPos();
    ImGui::SetCursorPosX(18 * s);
    if (ImGui::Button("Sonic Heroes recomp", ImVec2(side - 36 * s, 0)))
        ShellExecuteW(nullptr, L"open", L"https://github.com/teclilla18/sonic-heroes-recomp", nullptr, nullptr, SW_SHOWNORMAL);
    std::string upd = update_tag();
    if (!upd.empty()) {  /* a newer release: a gold button to its download page, above Quit */
        ImGui::SetCursorPos(ImVec2(18 * s, std::max(ImGui::GetCursorPosY() + 20 * s, H - 180 * s)));
        ImGui::PushTextWrapPos(side - 18 * s);
        ImGui::TextColored(kGoldV, "Update available: %s", upd.c_str());
        ImGui::PopTextWrapPos();
        ImGui::SetCursorPosX(18 * s);
        ImGui::PushStyleColor(ImGuiCol_Button, kGoldV);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.08f, 0.08f, 0.12f, 1));
        if (ImGui::Button("See what's new", ImVec2(side - 36 * s, 0))) g_page = P_UPDATE;
        ImGui::PopStyleColor(2);
    }
    ImGui::EndChild();
    dl->AddLine(ImVec2(0, H - 64 * s), ImVec2(side, H - 64 * s), kLine);
    ImGui::SetCursorPos(ImVec2(26 * s, H - 64 * s + (64 * s - ImGui::GetFrameHeight()) / 2));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    if (ImGui::Button("Quit")) PostQuitMessage(0);
    ImGui::PopStyleColor();

    /* banner: the picture from the player's disc (or a plain gradient), darkened on the left under the title */
    if (!music_page) {
    float bx = side + 1, bw = W - bx;
    if (g_banner.srv) {
        // Contain the complete composition: no stretching or UV cropping on ultrawide windows.
        auto art = installer_layout::contain(bx, 0, bw, banner, (float)g_banner.w, (float)g_banner.h);
        dl->AddImage((ImTextureID)(intptr_t)g_banner.srv, ImVec2(art.x, art.y), ImVec2(art.x + art.w, art.y + art.h));
    } else {
        dl->AddRectFilledMultiColor(ImVec2(bx, 0), ImVec2(W, banner), IM_COL32(24, 58, 140, 255), IM_COL32(40, 120, 220, 255),
                                    IM_COL32(20, 40, 100, 255), IM_COL32(12, 22, 60, 255));
    }
    dl->AddRectFilledMultiColor(ImVec2(bx, 0), ImVec2(bx + bw * 0.62f, banner), IM_COL32(10, 12, 20, 235), IM_COL32(10, 12, 20, 0),
                                IM_COL32(10, 12, 20, 0), IM_COL32(10, 12, 20, 235));
    dl->AddLine(ImVec2(bx, banner), ImVec2(W, banner), kGold, 2 * s);
    ImGui::SetCursorPos(ImVec2(bx + 30 * s, banner - 98 * s));
    ImGui::PushFont(g_font_title, kSizeTitle * g_dpi);
    ImGui::TextUnformatted("Sonic Riders");
    ImGui::PopFont();
    ImGui::SetCursorPos(ImVec2(bx + 30 * s, banner - 46 * s));
    ImGui::PushFont(g_font_small, kSizeSmall * g_dpi);
    ImGui::TextColored(kGoldV, "%s", g_mode == M_SWITCH2 ? "Static recompilation for Nintendo Switch 2  \xC2\xB7  GXEE8P" : switch_installer() ? "Static recompilation for Nintendo Switch  \xC2\xB7  GXEE8P"
                                     : g_mode == M_ANDROID ? "Static recompilation for Android  \xC2\xB7  GXEE8P"
                                     : g_mode == M_PS5 ? "Static recompilation for PlayStation 5  \xC2\xB7  GXEE8P"
                                                           : "Static recompilation for PC  \xC2\xB7  GXEE8P");
    ImGui::PopFont();
    }

    /* page */
    float pad = layout.pad;
    if (music_page) {  /* its own dark page, edge to edge */
        dl->AddRectFilled(ImVec2(side + 1, 0), ImVec2(W, H - bar), IM_COL32(0x0E, 0x12, 0x22, 255));
        ImGui::SetCursorPos(ImVec2(side + 1 + 16 * s, 16 * s));
        ImGui::BeginChild("page", ImVec2(std::max(1.0f, W - side - 1 - 32 * s), std::max(1.0f, H - bar - 22 * s)), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    } else {
    ImGui::SetCursorPos(ImVec2(layout.content_x, banner + 20 * s));
    ImGui::BeginChild("page", ImVec2(layout.content_w, std::max(1.0f, H - banner - bar - 28 * s)), ImGuiChildFlags_None);
    }
    float pw = ImGui::GetContentRegionAvail().x;
    if ((g_page != P_MUSIC || child_running(g_game)) && !g_prev.key.empty()) preview_stop();  /* a song being listened to stops with the page, and when the game starts */
    switch (g_page) {
    case P_PLAY: installer() ? page_installer(pw) : page_play(pw); break;
    case P_GRAPHICS: page_graphics(pw); break;
    case P_GAME: page_game(pw); break;
    case P_MODS: installer() ? page_installer_zg() : page_mods(pw); break;
    case P_MUSIC: page_music(pw); break;
    case P_CONTROLS: page_controls(pw); break;
    case P_ABOUT: page_about(pw); break;
    case P_UPDATE: page_update(pw); break;
    }
    ImGui::EndChild();
    zq_frame();  /* the one-time Silver and Blaze question */

    /* bottom bar: status, Stop, PLAY / INSTALL AND PLAY */
    dl->AddLine(ImVec2(side + 1, H - bar), ImVec2(W, H - bar), kLine);
    float bh = 42 * s;
    ImGui::SetCursorPos(ImVec2(layout.content_x, H - bar + 10 * s));
    bool game_on = child_running(g_game), setup_on = child_running(g_setup);
    std::string blocker = installer() ? installer_blocker() : std::string();
    ImGui::PushTextWrapPos(layout.content_x + layout.content_w);
    if (installer() && g_status.empty() && g_install == INST_IDLE)
        ImGui::TextColored(blocker.empty() ? kGreen : kDim, "%s", blocker.empty() ? "\xE2\x9C\x93 Ready to build" : blocker.c_str());
    else if (game_on) ImGui::TextColored(kGreen, "\xE2\x97\x8F Running");
    else if (!g_status.empty()) ImGui::TextColored(g_install == INST_FAILED ? kRed : kGreen, "%s", g_status.c_str());
    else if (g_ready.built && g_ready.disc) ImGui::TextColored(kGreen, "\xE2\x9C\x93 Ready to play");
    else if (g_ready.built) ImGui::TextColored(kRed, "The disc image is missing from baserom\\");
    else ImGui::TextColored(kDim, "Not installed yet");
    ImGui::PopTextWrapPos();
    bool completed = g_install == INST_DONE;
    float playw = (completed && installer() ? 130 : 220) * s, stopw = (completed ? 210 : 80) * s;
    ImGui::SetCursorPos(ImVec2(layout.content_x + layout.content_w - playw - 10 * s - stopw, H - bh - 12 * s));
    if (completed) {
        if (big_button("Open Output Folder", ImVec2(stopw, bh), false, true)) open_output_folder();
    } else if (big_button("Stop", ImVec2(stopw, bh), false, game_on || setup_on)) {
        stop_child(g_game);
        stop_child(g_setup);
    }
    ImGui::SameLine(0, 10 * s);
    if (installer()) {
        if (g_install == INST_DONE) {
            if (big_button("CLOSE", ImVec2(playw, bh), true, true)) PostQuitMessage(0);
        } else if (big_button("BUILD AND INSTALL", ImVec2(playw, bh), true,
                              !setup_on && g_install != INST_RUNNING && blocker.empty()))
            start_installer();
    } else if (!g_ready.built) {
        if (big_button("INSTALL AND PLAY", ImVec2(playw, bh), true, !setup_on && !g_disc_choice.empty() && g_ready.setup))
            start_install(g_disc_choice);
    } else if (g_ready.stale) {  /* finish the unpacked update first (then PLAY as usual) */
        if (big_button("FINISH UPDATE", ImVec2(playw, bh), true, !game_on && !setup_on && g_ready.disc && g_ready.setup)) {
            DeleteFileW(path(L"build\\launcher\\rebuild_after_update").c_str());
            start_install(g_ready.disc_path);
        }
    } else if (big_button("PLAY", ImVec2(playw, bh), true, !game_on && !setup_on && g_ready.disc)) {
        play();
    }
    ImGui::End();
}

/* SR_LAUNCHER_TEST="<seconds>[;key=value,...]" (testing): sets those settings as the pages would, presses PLAY,
 * presses Stop after <seconds> (unless the game closed itself), and writes build\launcher\test.txt: start, stop,
 * exit code, and the settings read back after the game closed (the F1 menu's changes) */
const char* g_test;
std::string g_test_log;
void test_note(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    g_test_log += b;
    g_test_log += "\n";
}
std::string settings_text() {
    char b[256];
    snprintf(b, sizeof b, "screen=%d show_fps=%d chaos_emerald_shop=%d fullscreen=%d framerate=%d pc_fps=%d hud_stretch=%d fov=%d pad_background=%d sharpness=%d",
             g_set.screen, g_set.show_fps, g_set.chaos_emerald_shop, g_set.fullscreen, g_set.framerate, g_set.pc_fps,
             g_set.hud_stretch, g_set.fov, g_set.pad_background, g_set.sharpness);
    return b;
}
/* called once a frame; true when the test is over */
bool test_step(int frame) {
    static double t0;
    static int phase;  /* 0 waiting, 1 game running, 2 game closed */
    if (phase == 0 && frame == 20) {
        std::string spec = g_test;
        size_t semi = spec.find(';');
        if (semi != std::string::npos) {
            std::string sets = spec.substr(semi + 1) + ",";
            for (size_t a = 0, b; (b = sets.find(',', a)) != std::string::npos; a = b + 1) {
                std::string kv = sets.substr(a, b - a);
                size_t eq = kv.find('=');
                if (eq == std::string::npos) continue;
                if (int* p = setting_ptr(kv.substr(0, eq))) {
                    *p = atoi(kv.c_str() + eq + 1);
                    g_set_dirty = true;
                }
                for (int i = 0; i < kNBinds; i++)  /* key.A=Space, pad.Z=leftshoulder: as the Controls page would */
                    if (kv.compare(4, eq - 4, kBinds[i].id) == 0 && eq > 4) {
                        if (!kv.compare(0, 4, "key.")) g_key[i] = kv.substr(eq + 1);
                        else if (!kv.compare(0, 4, "pad.") && kBinds[i].pad) g_pad[i] = kv.substr(eq + 1);
                        else continue;
                        g_ctl_dirty = true;
                    }
            }
        }
        test_note("before PLAY: %s", settings_text().c_str());
        play();
        test_note("PLAY: %s", g_status.c_str());
        t0 = ImGui::GetTime();
        phase = 1;
    } else if (phase == 1) {
        bool on = child_running(g_game);
        if (on && ImGui::GetTime() - t0 > atof(g_test)) {
            test_note("still running after %.0f s: Stop", ImGui::GetTime() - t0);
            stop_child(g_game);
        } else if (!on) {
            test_note("game closed after %.1f s, exit code %lu", ImGui::GetTime() - t0, (unsigned long)g_game.exit_code);
            phase = 2;
        }
    } else if (phase == 2) {  /* poll_children has read the settings again */
        test_note("after the game: %s; status \"%s\"", settings_text().c_str(), g_status.c_str());
        write_text(path(L"build\\launcher\\test.txt"), g_test_log);
        return true;
    }
    return false;
}

/* SR_LAUNCHER_INSTALL=<disc image> (testing, e.g. tools/sandbox_test.py --launcher): picks that disc and presses
 * INSTALL AND PLAY, waits for the setup, writes launcher_test.txt in the game folder (result, last setup lines,
 * the ready check) and quits with exit code 0 when the game is installed and PLAY is ready, else 1. In installer mode
 * it presses BUILD AND INSTALL with the defaults (Switch: no SD card unless SR_INSTALLER_SD; Android: no phone install,
 * licence accepted) and passes when the setup succeeds */
const char* g_install_test;
int g_install_test_exit = 1;
void save_backbuffer(const std::wstring& file);
bool install_test_step(int frame) {
    if (frame == 20) {
        g_disc_choice = widen(g_install_test);
        if (installer()) {
            g_ic.sd = getenv("SR_INSTALLER_SD") ? widen(getenv("SR_INSTALLER_SD")) : L"";
            g_ic.copy_iso = false;
            g_ic.phone_install = false;
            g_ic.license = true;
            start_installer();
        } else start_install(g_disc_choice);
        return false;
    }
    if (frame < 20 || g_install == INST_RUNNING) return false;
    refresh_ready();
    bool ok = g_install == INST_DONE && (installer() || (g_ready.built && g_ready.disc));
    std::wstring output = installer_output_folder();
    ok = ok && exists(output);
    std::string rep = std::string(ok ? "PASS" : "FAIL") + ": install " +
                      (g_install == INST_DONE ? "done" : g_install == INST_FAILED ? "failed" : "not started") +
                      ", setup exit code " + std::to_string(g_setup.exit_code) + ", game built " + (g_ready.built ? "yes" : "no") +
                      ", disc in baserom " + (g_ready.disc ? "yes" : "no") + ", status \"" + g_status + "\"\n";
    {
        std::lock_guard<std::mutex> lk(g_log_mx);
        for (size_t i = g_log.size() > 15 ? g_log.size() - 15 : 0; i < g_log.size(); i++) rep += "  " + g_log[i] + "\n";
    }
    rep += "Output folder: " + narrow(output) + "\n";
    save_backbuffer(path(L"launcher_completion.png"));
    write_text(path(L"launcher_test.txt"), rep);
    g_install_test_exit = ok ? 0 : 1;
    return true;
}

/* the install's next steps, checked every frame */
void poll_children() {
    static bool game_was;
    bool game_on = child_running(g_game);
    if (game_was && !game_on) {  /* the game closed: it may have changed its settings (F1 menu) */
        g_status.clear();
        settings_load();
        refresh_ready();
    }
    game_was = game_on;
    if (g_install == INST_RUNNING && g_setup.done && installer()) {
        g_install = g_setup.exit_code == 0 ? INST_DONE : INST_FAILED;
        g_status = g_install == INST_DONE ? "Done." : "The build failed: see the messages (setup.log has all of them).";
        return;
    }
    if (g_install == INST_RUNNING && g_setup.done) {
        refresh_ready();
        if (g_setup.exit_code == 0 && g_ready.built) {
            g_install = INST_DONE;
            g_status = "Installed. Press PLAY.";
            settings_load();
        }
        else {
            g_install = INST_FAILED;
            g_status = "The install failed: see the messages above (setup.log has all of them).";
        }
    }
}

/* SR_LAUNCHER_SHOT=<file.png> (testing): the back buffer as a PNG through WIC */
const char* g_shot_file;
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
            WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;  /* the PNG encoder's own format */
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

/* ---------------------------------------------------------------- window */

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (ImGui_ImplWin32_WndProcHandler(h, m, w, l)) return 1;
    switch (m) {
    case WM_SIZE:
        if (g_dev && w != SIZE_MINIMIZED && LOWORD(l) && HIWORD(l)) {
            g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
            if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
            if (SUCCEEDED(g_swap->ResizeBuffers(0, LOWORD(l), HIWORD(l), DXGI_FORMAT_UNKNOWN, 0))) create_rtv();
        }
        return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(w) / 96.0f;
        if (ImGui::GetCurrentContext()) apply_style(g_dpi);
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)l;
        UINT dpi = GetDpiForWindow(h);
        if (!dpi) dpi = 96;
        MONITORINFO mi = {sizeof mi};
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        if (getenv("SR_LAUNCHER_UI_TEST") && getenv("SR_LAUNCHER_SHOT")) {
            mm->ptMaxTrackSize.x = 10000;
            mm->ptMaxTrackSize.y = 10000;
        }
        /* never narrower than the Custom Music page's three columns at a comfortable size (user, 2026-12-10); the
         * installers have no such page */
        mm->ptMinTrackSize.x = std::min<LONG>(MulDiv(installer() ? 860 : kMusicWindowW, dpi, 96), mi.rcWork.right - mi.rcWork.left);
        mm->ptMinTrackSize.y = std::min<LONG>(MulDiv(560, dpi, 96), mi.rcWork.bottom - mi.rcWork.top);
        return 0;
    }
    case WM_DROPFILES: {  /* songs dropped on the Music page */
        HDROP d = (HDROP)w;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) {
            wchar_t f[MAX_PATH];
            if (DragQueryFileW(d, i, f, MAX_PATH)) g_mus_dropped.push_back(f);
        }
        DragFinish(d);
        if (g_page != P_MUSIC) { g_mus_dropped.clear(); g_status = "Open Custom Music first, then drop your songs on it."; }
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_root = exe;
    g_root = g_root.substr(0, g_root.find_last_of(L"\\/"));
    /* started from a build folder (e.g. build\launcher\): use the nearest parent that holds the port (setup\) */
    for (std::wstring d = g_root; !exists(g_root + L"\\setup\\setup.ps1");) {
        size_t cut = d.find_last_of(L"\\/");
        if (cut == std::wstring::npos) break;
        d = d.substr(0, cut);
        if (exists(d + L"\\setup\\setup.ps1")) { g_root = d; break; }
    }
    SetCurrentDirectoryW(g_root.c_str());
    if (const wchar_t* tp = _wgetenv(L"SR_LAUNCHER_ADDPACK")) {  /* testing: Add texture pack, result to stdout, quit */
        texpack_install(tp);
        mods_load();
        mods_save();
        printf("%d %s\n", (int)g_tp_state, g_tp_msg.c_str());
        return g_tp_state == 2 ? 0 : 1;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::string v = read_text(path(L"VERSION"));
    g_version = v.substr(0, v.find_first_of("\r\n"));
    {  /* installer mode: by the program's name ("Install Sonic Riders (Switch).exe"), or SR_INSTALLER for tests */
        wchar_t me[MAX_PATH];
        GetModuleFileNameW(nullptr, me, MAX_PATH);
        std::string name = narrow(me);
        name = name.substr(name.find_last_of("\\/") + 1);
        if (const char* e = getenv("SR_INSTALLER")) name = e;
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return (char)tolower(ch); });
        if (name.find("ps5") != std::string::npos || name.find("playstation") != std::string::npos) g_mode = M_PS5;
        else if (name.find("switch 2") != std::string::npos || name.find("switch2") != std::string::npos) g_mode = M_SWITCH2;
        else if (name.find("switch") != std::string::npos) g_mode = M_SWITCH;
        else if (name.find("android") != std::string::npos) g_mode = M_ANDROID;
        if (installer()) load_install_choices();
        if (switch_installer()) find_sd_cards();
        if (g_mode == M_PS5) find_ps5s();
        if (wcsstr(GetCommandLineW(), L"--after-update")) g_after_update = true;
        if (wcsstr(GetCommandLineW(), L"--by-itself")) g_was_by_itself = true;
        if (wcsstr(GetCommandLineW(), L"--then-play")) g_then_play = true;
        if (wcsstr(GetCommandLineW(), L"--then-close")) g_then_close = true;
        if (wcsstr(GetCommandLineW(), L"--in-game")) g_in_game = true;
        if (wcsstr(GetCommandLineW(), L"--went-back")) {
            g_was_by_itself = false;
            g_status = "You are on " + g_version.substr(0, g_version.find(' ')) + " again.";
        }
        const bool again = wcsstr(GetCommandLineW(), L"--again") != nullptr;
        if ((g_in_game || g_then_close || again) && !claim_work(again ? 20000 : 0) && (g_in_game || g_then_close)) ExitProcess(0);
        if (const wchar_t* wp = wcsstr(GetCommandLineW(), L"--wait ")) g_wait_game = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)_wtoi(wp + 7));
        /* --iso <path> or --iso=<path>: pre-selects the disc image (RecompLauncher passes the player's copy) */
        int argc = 0;
        bool prepare = false, play_now = false, window = false;
        if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
            for (int i = 1; i < argc; i++) {
                std::wstring a = argv[i], d;
                if (a == L"--iso" && i + 1 < argc) d = argv[++i];
                else if (a.rfind(L"--iso=", 0) == 0) d = a.substr(6);
                if (!d.empty() && exists(d)) g_disc_choice = d;
                if (a == L"--prepare") prepare = true;
                if (a == L"--play") play_now = true;
                if (a == L"--window") window = true;
            }
            LocalFree(argv);
        }
        /* recomplauncher.json: "prepare" (RecompLauncher's Easy Setup step) and "start". --window opens this launcher
         * instead of the game: the player's choice on the game's page in RecompLauncher */
        if (prepare) ExitProcess(prepare_game());
        if (play_now && !window) {
            refresh_ready();
            if (g_ready.built && g_ready.disc) {
                Child game;
                if (start_child(game, L"\"" + path(L"build\\host-mingw\\sonicriders.exe") + L"\"", {}, false, false, nullptr)) {
                    game.reader.join();
                    ExitProcess(game.exit_code);
                }
            }  /* not built yet: this window can do it */
        }
    }
    if (!(getenv("SR_LAUNCHER_UI_TEST") && getenv("SR_LAUNCHER_SHOT"))) start_update_check();
    else g_update_done = true;
    if (!g_in_game) forget_old_files();
    DeleteFileW((self_exe() + L".old").c_str());  /* left by an update (the exe that ran it) */

    WNDCLASSEXW wc = {sizeof wc, CS_CLASSDC, wndproc, 0, 0, inst, LoadIconW(inst, L"APPICON"), LoadCursorW(nullptr, IDC_ARROW),
                      nullptr, nullptr, L"SonicRidersLauncher", nullptr};
    RegisterClassExW(&wc);
    float dpi = GetDpiForSystem() / 96.0f;
    g_dpi = dpi;
    int ww = (int)((installer() ? 1280 : kMusicWindowW) * dpi), wh = (int)((installer() ? 820 : 880) * dpi);
    RECT work;  /* not bigger than the screen's free area (taskbar excluded) */
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        ww = std::min(ww, (int)(work.right - work.left));
        wh = std::min(wh, (int)(work.bottom - work.top));
    }
    const wchar_t* title = g_mode == M_SWITCH2 ? L"Sonic Riders - Switch 2 installer" : switch_installer() ? L"Sonic Riders - Switch installer"
                           : g_mode == M_ANDROID ? L"Sonic Riders - Android installer"
                           : g_mode == M_PS5 ? L"Sonic Riders - PS5 installer" : L"Sonic Riders";
    HWND hwnd = CreateWindowW(wc.lpszClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, ww, wh,
                              nullptr, nullptr, inst, nullptr);
    DragAcceptFiles(hwnd, TRUE);  /* songs dropped on the Music page (WM_DROPFILES) */
    BOOL dark = TRUE;  /* dark title bar (Windows 10 2004+ / 11) */
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    if (!create_device(hwnd)) {
        MessageBoxW(hwnd, L"Could not start Direct3D 11.", L"Sonic Riders", MB_ICONERROR);
        return 1;
    }
    g_shot_file = getenv("SR_LAUNCHER_SHOT");  /* testing: save the window's picture and quit */
    g_test = getenv("SR_LAUNCHER_TEST");
    g_install_test = getenv("SR_LAUNCHER_INSTALL");
    const char* upd_test = getenv("SR_LAUNCHER_UPDATE_TEST");
    /* SR_LAUNCHER_PAGE keeps its old numbers for test scripts: 1 (the removed Online page) opens Play */
    if (const char* pg = getenv("SR_LAUNCHER_PAGE")) { int n = atoi(pg); g_page = std::clamp(n <= 1 ? 0 : n - 1, 0, P_COUNT - 1); }
    /* testing the Custom Music page: SR_LAUNCHER_MUSIC_CAT=<1-19> chooses the stage or menu, SR_LAUNCHER_MUSIC_ADD=
     * <file>;<file> adds songs as a drop would, SR_LAUNCHER_MUSIC_SET="<entry>=<0-3>,shuffle=<0|1>,play=<entry>" clicks
     * choices (entry 0 = the original), SR_LAUNCHER_MUSIC_PLAY=<entry> starts a preview (silent with SR_LAUNCHER_SHOT),
     * SR_LAUNCHER_MUSIC_SIM=<races> writes simulated shares next to the picture */
    if (g_page == P_MUSIC && g_shot_file) music_test_setup();
    if (const char* zg = getenv("SR_LAUNCHER_ZG")) zg_start(widen(zg));  /* testing: Add Silver and Blaze from this disc image / folder */
    if (g_shot_file || g_test || g_install_test || upd_test) {  /* drawn off-screen, without taking the focus */
        SetWindowPos(hwnd, nullptr, -10000, -10000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    } else if (g_in_game) {  /* never shown */
    } else if (g_then_close || getenv("SR_MINIMIZED")) {  /* scripted runs, as in the game */
        ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    } else {
        ShowWindow(hwnd, show);
        UpdateWindow(hwnd);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    load_fonts(dpi);
    apply_style(dpi);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);

    settings_load();
    mods_load();
    controls_load();
    refresh_ready();
    if (const char* f = getenv("SR_LAUNCHER_IMPORT")) {  /* testing: Import save into this PC's card, as the button does */
        if (import_load(f)) { import_targets(); import_now(g_imp_targets[0]); }
    }
    reload_banner();

    // Render-only regression matrix. Production installs use the real child-process state above.
    const char* ui_test = g_shot_file ? getenv("SR_LAUNCHER_UI_TEST") : nullptr;
    int test_w = 0, test_h = 0, test_dpi = 96, test_state = 0;
    if (ui_test && sscanf(ui_test, "%dx%d@%d:%d", &test_w, &test_h, &test_dpi, &test_state) == 4) {
        test_w = std::clamp(test_w, 640, 7680);
        test_h = std::clamp(test_h, 480, 4320);
        test_dpi = std::clamp(test_dpi, 96, 288);
        g_dpi = test_dpi / 96.0f;
        apply_style(g_dpi);
        RECT r = {0, 0, test_w, test_h};
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
        SetWindowPos(hwnd, nullptr, -10000, -10000, r.right - r.left, r.bottom - r.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        g_install = std::clamp(test_state, (int)INST_IDLE, (int)INST_FAILED);
        g_setup.done = g_install != INST_RUNNING;
        g_step = 7;
        g_step_text = "7/7 Installing";
        g_status = g_install == INST_DONE ? "Done." : g_install == INST_FAILED ? "Install failed. See setup.log." : "";
        g_log = {"== 6/7 Building", "Example compiler message with a long path in a folder with spaces: build/output/a deliberately long nested directory/example.cpp: build completed successfully.",
                 "== 7/7 Installing", "The original full output remains available in setup.log."};
    }

    bool quit = false;
    int frames = 0;
    while (!quit) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) quit = true;
        }
        if (quit) break;
        if (IsIconic(hwnd) || g_in_game) {
            Sleep(50);
            in_game_report();
            poll_children();
            auto_build_after_update();  /* also when minimized */
            poll_update();
            auto_update_tick();
            continue;
        }
        poll_children();
        poll_update();
        auto_build_after_update();
        auto_update_tick();
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        if (ui_test && getenv("SR_LAUNCHER_UI_OPEN") && (frames == 10 || frames == 11)) {
            RECT client; GetClientRect(hwnd, &client);
            auto l = installer_layout::measure((float)client.right, (float)client.bottom, g_dpi);
            float play_w = (installer() ? 130 : 220) * g_dpi;
            ImGui::GetIO().AddMousePosEvent(l.content_x + l.content_w - play_w - 115 * g_dpi,
                                          client.bottom - 33 * g_dpi);
            ImGui::GetIO().AddMouseButtonEvent(0, frames == 10);
        }
        ImGui::NewFrame();
        RECT rc;
        GetClientRect(hwnd, &rc);
        draw_ui((float)(rc.right - rc.left), (float)(rc.bottom - rc.top));
        ImGui::Render();
        const float clear[4] = {20 / 255.0f, 24 / 255.0f, 36 / 255.0f, 1};
        if (!g_rtv) { Sleep(10); continue; }
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        ++frames;
        if (ui_test && frames == 5) save_backbuffer(widen(std::string(g_shot_file) + ".max.png"));
        if (ui_test && frames == 4) ShowWindow(hwnd, SW_MAXIMIZE);
        if (ui_test && frames == 6) ShowWindow(hwnd, SW_RESTORE);
        if (ui_test && frames == 8) {
            RECT r;
            r = {0, 0, test_w, test_h};
            AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
            OffsetRect(&r, -10000, -10000);
            SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(test_dpi, test_dpi), (LPARAM)&r);
        }
        if (g_test && test_step(frames)) break;
        if (g_install_test && install_test_step(frames)) break;
        /* SR_LAUNCHER_UPDATE_TEST=1 (testing): once the check found an update, presses DOWNLOAD AND INSTALL, waits,
         * writes build\update_test.txt (result, the steps' last lines) and quits (exit code 0 = updated) */
        if (upd_test && g_update_done && frames > 20) {
            static bool started;
            if (!started) {
                started = true;
                if (update_tag().empty()) {
                    write_text(path(L"build\\update_test.txt"), "FAIL: no update found\n");
                    g_install_test_exit = 1;
                    break;
                }
                start_update_download();
            }
            int st = g_upd_state;
            if (st == UPD_DONE || st == UPD_FAILED) {
                std::string rep = std::string(st == UPD_DONE ? "PASS" : "FAIL") + ": update to " + update_tag() + ", " +
                                  std::to_string(g_upd_got) + " bytes" + (st == UPD_FAILED ? ", " + g_upd_error : "") + "\n";
                {
                    std::lock_guard<std::mutex> lk(g_log_mx);
                    for (const std::string& l : g_log) rep += "  " + l + "\n";
                }
                write_text(path(L"build\\update_test.txt"), rep);
                g_install_test_exit = st == UPD_DONE ? 0 : 1;
                break;
            }
        }
        static int zg_settled = 0;  /* SR_LAUNCHER_ZG: the picture waits for the build and a few frames more */
        zg_settled = g_zg_state == 1 ? 0 : zg_settled + 1;
        if (g_shot_file && frames >= 20 && zg_settled > 3 && ((g_update_done && !notes_pictures_loading() && !music_busy()) || frames >= 3000)) {  /* fonts, textures, update check settled */
            save_backbuffer(widen(g_shot_file));
            if (ui_test) {
                RECT client; GetClientRect(hwnd, &client);
                D3D11_TEXTURE2D_DESC desc = {};
                ID3D11Texture2D* back = nullptr;
                g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
                if (back) { back->GetDesc(&desc); back->Release(); }
                char report[512];
                snprintf(report, sizeof report, "client=%ldx%ld backbuffer=%ux%u dpi=%.2f state=%d columns=%d output=%s\n",
                         client.right, client.bottom, desc.Width, desc.Height, g_dpi, g_install,
                         installer_layout::columns(installer_layout::measure((float)client.right, (float)client.bottom, g_dpi).content_w, g_dpi),
                         narrow(installer_output_folder().substr(g_root.size() + 1)).c_str());
                write_text(widen(std::string(g_shot_file) + ".txt"), report);
            }
            break;
        }
        g_swap->Present(1, 0);
        /* settings are written when they change (and before PLAY), so the game always reads the latest */
        static double last_save;
        if ((g_set_dirty || g_mods_dirty || g_ctl_dirty) && ImGui::GetTime() - last_save > 0.5) {
            if (g_set_dirty && !child_running(g_game)) settings_save();
            if (g_mods_dirty) mods_save();
            if (g_ctl_dirty) controls_save();
            last_save = ImGui::GetTime();
        }
    }
    if (g_set_dirty) settings_save();
    if (g_mods_dirty) mods_save();
    if (g_ctl_dirty) controls_save();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (g_setup.reader.joinable()) g_setup.reader.detach();
    if (g_game.reader.joinable()) g_game.reader.detach();
    if (g_upd_child.reader.joinable()) g_upd_child.reader.detach();
    if (g_zg.reader.joinable()) g_zg.reader.detach();
    return g_install_test || upd_test ? g_install_test_exit : 0;
}
