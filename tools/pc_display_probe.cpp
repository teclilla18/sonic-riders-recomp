// Windows desktop output check. Build with cl /EHsc pc_display_probe.cpp dxgi.lib user32.lib.
// No swap chain or display mode changes. Sample each attached output independently.
#define NOMINMAX
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <vector>

using Microsoft::WRL::ComPtr;

#ifdef RR_NVAPI
#include <nvapi.h>
static void nvidia_outputs() {
    if (NvAPI_Initialize() != NVAPI_OK) return;
    NvPhysicalGpuHandle cards[NVAPI_MAX_PHYSICAL_GPUS]{};
    NvU32 count = 0;
    if (NvAPI_EnumPhysicalGPUs(cards, &count) == NVAPI_OK) {
        for (NvU32 i = 0; i < count; ++i) {
            NvU32 n = 0;
            if (NvAPI_GPU_GetConnectedDisplayIds(cards[i], nullptr, &n, 0) != NVAPI_OK || !n) continue;
            std::vector<NV_GPU_DISPLAYIDS> ids(n);
            for (auto& d : ids) d.version = NV_GPU_DISPLAYIDS_VER;
            if (NvAPI_GPU_GetConnectedDisplayIds(cards[i], ids.data(), &n, 0) != NVAPI_OK) continue;
            for (NvU32 j = 0; j < n; ++j) {
                auto d = ids[j];
                NV_HDR_CAPABILITIES caps{};
                caps.version = NV_HDR_CAPABILITIES_VER;
                NvSBox rect{}, scan{};
                auto result = NvAPI_Disp_GetHdrCapabilities(d.displayId, &caps);
                NvAPI_GPU_GetScanoutConfiguration(d.displayId, &rect, &scan);
                printf("NVIDIA connector %u, active %u, %dx%d, HDR PQ %s\n",
                       j, d.isActive, scan.sWidth, scan.sHeight, result != NVAPI_OK ? "unknown" :
                       caps.isST2084EotfSupported ? "supported" : "unsupported");
            }
        }
    }
    for (NvU32 i = 0; i < NVAPI_MAX_DISPLAYS; ++i) {
        NvDisplayHandle display{};
        if (NvAPI_EnumNvidiaDisplayHandle(i, &display) != NVAPI_OK) break;
        NvAPI_ShortString name{};
        NvAPI_GetAssociatedNvidiaDisplayName(display, name);
        NvU32 start = 0, end = 0;
        if (NvAPI_GetVBlankCounter(display, &start) != NVAPI_OK) continue;
        ULONGLONG t = GetTickCount64();
        Sleep(2000);
        if (NvAPI_GetVBlankCounter(display, &end) == NVAPI_OK)
            printf("NVIDIA %s, %.1f blanks/s\n", name, 1000.0 * (end - start) / (GetTickCount64() - t));
    }
    NvAPI_Unload();
}
#endif

static void active_paths() {
    UINT32 n = 0, m = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &n, &m)) return;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(n);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(m);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &n, paths.data(), &m, modes.data(), nullptr)) return;
    for (UINT32 i = 0; i < n; i++) {
        const auto& src = paths[i].sourceInfo;
        const auto& dst = paths[i].targetInfo;
        DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
        name.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(name), src.adapterId, src.id};
        DISPLAYCONFIG_TARGET_DEVICE_NAME panel{};
        panel.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(panel), dst.adapterId, dst.id};
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO hdr{};
        hdr.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof(hdr), dst.adapterId, dst.id};
        DisplayConfigGetDeviceInfo(&name.header);
        DisplayConfigGetDeviceInfo(&panel.header);
        bool ok = !DisplayConfigGetDeviceInfo(&hdr.header);
        printf("Active path %ls %ls %.2f Hz, advanced color %s\n", name.viewGdiDeviceName,
               panel.monitorFriendlyDeviceName, double(dst.refreshRate.Numerator) / std::max(1u, dst.refreshRate.Denominator),
               !ok ? "unknown" : hdr.advancedColorEnabled ? "enabled" :
               hdr.advancedColorSupported ? "supported but disabled" : "unavailable");
    }
}

int main() {
    active_paths();
#ifdef RR_NVAPI
    nvidia_outputs();
#endif
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return 1;
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    unsigned measured = 0;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> gpu;
        if (FAILED(factory->EnumAdapters1(i, &gpu))) break;
        DXGI_ADAPTER_DESC1 card{};
        gpu->GetDesc1(&card);
        for (UINT j = 0;; ++j) {
            ComPtr<IDXGIOutput> out;
            if (FAILED(gpu->EnumOutputs(j, &out))) break;
            DXGI_OUTPUT_DESC desc{};
            if (FAILED(out->GetDesc(&desc)) || !desc.AttachedToDesktop) continue;
            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            if (!EnumDisplaySettingsW(desc.DeviceName, ENUM_CURRENT_SETTINGS, &mode)) continue;
            printf("%ls %ls %lux%lu %lu Hz", card.Description, desc.DeviceName,
                   mode.dmPelsWidth, mode.dmPelsHeight, mode.dmDisplayFrequency);
            ComPtr<IDXGIOutput6> color;
            DXGI_OUTPUT_DESC1 info{};
            if (SUCCEEDED(out.As(&color)) && SUCCEEDED(color->GetDesc1(&info)))
                printf(" %u bit, color space %d, HDR %s, peak %.0f nits", info.BitsPerColor, int(info.ColorSpace),
                       info.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? "active" : "inactive",
                       info.MaxLuminance);
            printf("\n");
            LARGE_INTEGER previous{};
            std::vector<double> times;
            for (int k = 0; k <= 180; ++k) {
                if (FAILED(out->WaitForVBlank())) break;
                LARGE_INTEGER now;
                QueryPerformanceCounter(&now);
                if (k) times.push_back((now.QuadPart - previous.QuadPart) * 1000.0 / hz.QuadPart);
                previous = now;
            }
            if (times.size() != 180) { printf("  vblank unavailable\n"); continue; }
            std::sort(times.begin(), times.end());
            if (times[90] < 0.5) { printf("  vblank wait unsupported\n"); continue; }
            printf("  180 blanking intervals, median %.3f ms (%.2f Hz), p95 %.3f ms\n",
                   times[90], 1000.0 / times[90], times[171]);
            measured++;
        }
    }
    return measured ? 0 : 2;
}
