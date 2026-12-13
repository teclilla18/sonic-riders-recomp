// Optional Windows presenter. The OpenGL scene, HUD and screenshots stay intact.
// Share the completed picture with D3D11 on the same adapter, without a CPU copy.
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <gl/GL.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <memory>
#ifdef RR_NVAPI
#include <nvapi.h>
#endif
#include "../pc_display.h"
using Microsoft::WRL::ComPtr;

namespace {
struct Failure { const char* op; long code; };
#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) throw Failure{#call,hr_}; } while (0)
#define REQUIRE(call) do { if (!(call)) throw Failure{#call,(long)GetLastError()}; } while (0)

static const char shader[] = R"(
Texture2D<float4> scene : register(t0);
cbuffer Light : register(b0) { float white; float peak; float expand; float unused; };
float4 vs(uint id:SV_VertexID):SV_Position {
    return float4(id==1 ? 3 : -1, id==2 ? -3 : 1, 0, 1);
}
float4 ps(float4 p:SV_Position):SV_Target {
    float3 rgb = scene.Load(int3(p.xy, 0)).rgb;
    if (expand == 0) return float4(rgb, 1);
    // Windows scRGB uses 1.0 for 80 nits. Expand bright chromatic lights,
    // keeping neutral text and diffuse surfaces at or below paper white.
    float3 linearRGB = lerp(rgb/12.92, pow((rgb+0.055)/1.055,2.4), step(0.04045,rgb));
    float high = max(linearRGB.r,max(linearRGB.g,linearRGB.b));
    float low = min(linearRGB.r,min(linearRGB.g,linearRGB.b));
    float amount = smoothstep(0.55,1,high)*smoothstep(0.05,0.75,high-low);
    float gain = lerp(white, peak, amount)/80.0;
    return float4(linearRGB*gain,1);
}
)";

struct Presenter {
    HWND parent{}, child{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGISwapChain3> swap;
    ComPtr<ID3D11Texture2D> shared;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> light;
    HANDLE interop{}, object{};
    GLuint texture{};
    bool locked{}, hdr{}, probe{}, tearing{}, reflex{}, nv{}, cardNvidia{};
    unsigned long long frame{};
    int w{}, h{};
    HMONITOR monitor{};
    float peak{};
    HANDLE (WINAPI *openDevice)(void*){};
    BOOL (WINAPI *closeDevice)(HANDLE){};
    HANDLE (WINAPI *registerObject)(HANDLE,void*,GLuint,GLenum,GLenum){};
    BOOL (WINAPI *unregisterObject)(HANDLE,HANDLE){};
    BOOL (WINAPI *lockObjects)(HANDLE,GLint,HANDLE*){};
    BOOL (WINAPI *unlockObjects)(HANDLE,GLint,HANDLE*){};

    void release_image() {
        if (locked) unlockObjects(interop,1,&object);
        locked = false;
        if (object) unregisterObject(interop,object);
        object = nullptr;
        if (texture) glDeleteTextures(1,&texture);
        texture = 0;
        view.Reset();
        shared.Reset();
    }
    ~Presenter() {
#ifdef RR_NVAPI
        if (reflex) {
            NV_SET_SLEEP_MODE_PARAMS s{};
            s.version = NV_SET_SLEEP_MODE_PARAMS_VER;
            NvAPI_D3D_SetSleepMode(device.Get(),&s);
        }
        if (nv) NvAPI_Unload();
#endif
        release_image();
        if (interop) closeDevice(interop);
        swap.Reset();
        if (child) DestroyWindow(child);
    }

    void display_info(RrDisplay& p) {
        monitor = MonitorFromWindow(parent,MONITOR_DEFAULTTONEAREST);
        CHECK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        for (UINT i=0;;++i) {
            ComPtr<IDXGIAdapter1> adapter;
            HRESULT hr = factory->EnumAdapters1(i,&adapter);
            if (hr==DXGI_ERROR_NOT_FOUND) break;
            CHECK(hr);
            for (UINT j=0;;++j) {
                ComPtr<IDXGIOutput> out;
                hr = adapter->EnumOutputs(j,&out);
                if (hr==DXGI_ERROR_NOT_FOUND) break;
                CHECK(hr);
                DXGI_OUTPUT_DESC d{};
                CHECK(out->GetDesc(&d));
                if (d.Monitor!=monitor) continue;
                DXGI_ADAPTER_DESC1 card{};
                CHECK(adapter->GetDesc1(&card));
                cardNvidia = card.VendorId==0x10de;
                ComPtr<IDXGIOutput6> output;
                DXGI_OUTPUT_DESC1 info{};
                bool capable = SUCCEEDED(out.As(&output)) && SUCCEEDED(output->GetDesc1(&info))
                            && info.ColorSpace==DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                hdr = (p.requested & RR_HDR) && capable;
                probe = (p.requested & RR_HDR_PROBE) != 0;
                peak = hdr && info.MaxLuminance >= 200 ? std::min(info.MaxLuminance,2000.0f) : 600.0f;
                if ((p.requested & RR_HDR) && !hdr) p.log("[display] Windows HDR not active on the window output");
                if (!hdr && !probe && !(cardNvidia && (p.requested & RR_REFLEX))) return;
                CHECK(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,
                                        D3D11_SDK_VERSION,&device,nullptr,&context));
                return;
            }
        }
    }

    bool init(RrDisplay& p) {
        p.active = 0;
        parent = WindowFromDC(wglGetCurrentDC());
        REQUIRE(parent);
        display_info(p);
        if (!device) return false;
#ifdef RR_NVAPI
        if ((p.requested & RR_REFLEX) && cardNvidia && NvAPI_Initialize()==NVAPI_OK) {
            nv = true;
            NV_SET_SLEEP_MODE_PARAMS s{};
            s.version = NV_SET_SLEEP_MODE_PARAMS_VER;
            s.bLowLatencyMode = 1;
            // Guest simulation is separate. Use driver pacing without synthetic simulation markers.
            auto result = NvAPI_D3D_SetSleepMode(device.Get(),&s);
            reflex = result==NVAPI_OK;
            p.log("[display] NVAPI low latency request %d", int(result));
        }
#endif
        if (!hdr && !probe && !reflex) return false;
#define WGL(fn,name) fn = reinterpret_cast<decltype(fn)>(wglGetProcAddress(name)); REQUIRE(fn)
        WGL(openDevice,"wglDXOpenDeviceNV");
        WGL(closeDevice,"wglDXCloseDeviceNV");
        WGL(registerObject,"wglDXRegisterObjectNV");
        WGL(unregisterObject,"wglDXUnregisterObjectNV");
        WGL(lockObjects,"wglDXLockObjectsNV");
        WGL(unlockObjects,"wglDXUnlockObjectsNV");
#undef WGL
        interop = openDevice(device.Get());
        REQUIRE(interop);
        for (int pixel=0;pixel<=1;++pixel) {
            ComPtr<ID3DBlob> code, errors;
            HRESULT hr = D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,pixel?"ps":"vs",
                                    pixel?"ps_5_0":"vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);
            if (FAILED(hr) && errors) p.log("[display] %s",(const char*)errors->GetBufferPointer());
            CHECK(hr);
            if (pixel) CHECK(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps));
            else CHECK(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs));
        }
        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth=16;
        buffer.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        CHECK(device->CreateBuffer(&buffer,nullptr,&light));
        // A separate non-interactive surface avoids mixing WGL and flip-model swaps on one HWND.
        child=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,L"STATIC",L"",WS_CHILD|WS_DISABLED,
                             0,0,p.width,p.height,parent,nullptr,GetModuleHandleW(nullptr),nullptr);
        REQUIRE(child);
        ComPtr<IDXGIFactory5> f5;
        BOOL allow=FALSE;
        tearing=SUCCEEDED(factory.As(&f5)) && SUCCEEDED(f5->CheckFeatureSupport(
                   DXGI_FEATURE_PRESENT_ALLOW_TEARING,&allow,sizeof allow)) && allow;
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width=p.width; desc.Height=p.height;
        desc.Format=(hdr || probe)?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count=1;
        desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount=2;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.Flags=tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        ComPtr<IDXGISwapChain1> sc;
        CHECK(factory->CreateSwapChainForHwnd(device.Get(),child,&desc,nullptr,nullptr,&sc));
        CHECK(sc.As(&swap));
        factory->MakeWindowAssociation(parent,DXGI_MWA_NO_ALT_ENTER);
        if (hdr || probe) {
            UINT support=0;
            auto space=DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
            CHECK(swap->CheckColorSpaceSupport(space,&support));
            REQUIRE(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT);
            CHECK(swap->SetColorSpace1(space));
        }
        if (!probe) ShowWindow(child,SW_SHOWNOACTIVATE);
        p.active=(reflex?RR_REFLEX:0)|(hdr?RR_HDR:0)|(probe?RR_HDR_PROBE:0);
        p.peak=hdr?peak:0;
        p.log("[display] DXGI FP16 %d, HDR %d, probe %d, low latency %d, tearing %d",hdr||probe,hdr,probe,reflex,tearing);
        return true;
    }
    void begin(RrDisplay& p) {
        ++frame;
#ifdef RR_NVAPI
        if (reflex) {
            auto rc=NvAPI_D3D_Sleep(device.Get());
            if (rc!=NVAPI_OK) throw Failure{"NvAPI_D3D_Sleep",int(rc)};
            mark(INPUT_SAMPLE);
            if (frame%600==120) {
                NV_GET_SLEEP_STATUS_PARAMS state{};
                state.version=NV_GET_SLEEP_STATUS_PARAMS_VER;
                auto code=NvAPI_D3D_GetSleepStatus(device.Get(),&state);
                p.log("[display] NVAPI status %d, low latency %d, sleep %d, interval %u us",int(code),
                      int(state.bLowLatencyMode),int(state.bUseGameSleep),state.sleepIntervalUs);
            }
        }
#endif
    }
#ifdef RR_NVAPI
    void mark(NV_LATENCY_MARKER_TYPE kind) {
        if (!reflex) return;
        NV_LATENCY_MARKER_PARAMS marker{};
        marker.version=NV_LATENCY_MARKER_PARAMS_VER;
        marker.frameID=frame;
        marker.markerType=kind;
        NvAPI_D3D_SetLatencyMarker(device.Get(), &marker);
    }
#endif
    void acquire(RrDisplay& p) {
        if (w!=p.width || h!=p.height) {
            release_image();
            w=p.width; h=p.height;
            context->ClearState();
            context->Flush();
            REQUIRE(SetWindowPos(child,nullptr,0,0,w,h,SWP_NOACTIVATE|SWP_NOZORDER));
            CHECK(swap->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,tearing?DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING:0));
            if (hdr || probe) CHECK(swap->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709));
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=w; desc.Height=h;
            desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            CHECK(device->CreateTexture2D(&desc,nullptr,&shared));
            CHECK(device->CreateShaderResourceView(shared.Get(),nullptr,&view));
            glGenTextures(1,&texture);
            object=registerObject(interop,shared.Get(),texture,GL_TEXTURE_2D,0x0002 /* WGL_ACCESS_WRITE_DISCARD_NV */);
            REQUIRE(object);
        }
        REQUIRE(lockObjects(interop,1,&object));
        locked=true;
        p.texture=texture;
    }

    void sample(RrDisplay& p, ID3D11Texture2D* image) {
        D3D11_TEXTURE2D_DESC desc{};
        image->GetDesc(&desc);
        desc.Usage=D3D11_USAGE_STAGING;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        desc.BindFlags=desc.MiscFlags=0;
        ComPtr<ID3D11Texture2D> cpu;
        CHECK(device->CreateTexture2D(&desc,nullptr,&cpu));
        context->CopyResource(cpu.Get(),image);
        D3D11_MAPPED_SUBRESOURCE map{};
        CHECK(context->Map(cpu.Get(),0,D3D11_MAP_READ,0,&map));
        if (desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM) {
            char path[96];
            sprintf_s(path, "build/display_%llu.rgba", (unsigned long long)frame);
            FILE* file=nullptr;
            if (!fopen_s(&file,path,"wb")) {
                for (int y=0;y<h;++y) fwrite(static_cast<char*>(map.pData)+y*map.RowPitch,4,w,file);
                fclose(file);
                p.log("[display] SDR readback %s %dx%d",path,w,h);
            }
            context->Unmap(cpu.Get(),0);
            return;
        }
        unsigned bright=0;
        float high=0;
        for (int y=0;y<h;y+=4) {
            auto row=reinterpret_cast<unsigned short*>(static_cast<char*>(map.pData)+y*map.RowPitch);
            for (int x=0;x<w;x+=4) {
                unsigned bits=std::max({row[4*x],row[4*x+1],row[4*x+2]});
                if (!bits || bits>=0x7c00) continue;
                float nits=80*ldexpf(1.0f+float(bits&1023)/1024,int(bits>>10)-15);
                high=std::max(high,nits);
                if (nits>p.paper_white+1) ++bright;
            }
        }
        context->Unmap(cpu.Get(),0);
        p.log("[display] hidden FP16 buffer peak %.1f nits, %u samples above paper white %d",high,bright,p.paper_white);
    }

    void present(RrDisplay& p) {
        REQUIRE(locked && unlockObjects(interop,1,&object));
        locked=false;
#ifdef RR_NVAPI
        mark(RENDERSUBMIT_START);
#endif
        ComPtr<ID3D11Texture2D> back;
        CHECK(swap->GetBuffer(0,IID_PPV_ARGS(&back)));
        ComPtr<ID3D11RenderTargetView> target;
        CHECK(device->CreateRenderTargetView(back.Get(),nullptr,&target));
        context->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        context->RSSetViewports(1,&viewport);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs.Get(),nullptr,0);
        context->PSSetShader(ps.Get(),nullptr,0);
        float data[]={std::min(float(p.paper_white),peak),peak,(hdr||probe)?1.0f:0.0f,0};
        context->UpdateSubresource(light.Get(),0,nullptr,data,0,0);
        context->PSSetConstantBuffers(0,1,light.GetAddressOf());
        context->PSSetShaderResources(0,1,view.GetAddressOf());
        context->Draw(3,0);
        ID3D11ShaderResourceView* empty=nullptr;
        context->PSSetShaderResources(0,1,&empty);
        context->OMSetRenderTargets(0,nullptr,nullptr);
        if ((probe || (p.requested & RR_DISPLAY_CHECK)) && (frame==600 || frame==5451 || frame==7601))
            sample(p,back.Get());
#ifdef RR_NVAPI
        mark(RENDERSUBMIT_END);
        mark(PRESENT_START);
#endif
        HRESULT result=swap->Present(p.vsync?1:0,!p.vsync && tearing?DXGI_PRESENT_ALLOW_TEARING:0);
#ifdef RR_NVAPI
        mark(PRESENT_END);
#endif
        CHECK(result);
    }
};
static std::unique_ptr<Presenter> session;
} // namespace

extern "C" __declspec(dllexport) int rr_display(RrDisplay* p,int op) {
    if (!p || p->size!=sizeof(*p)) return 0;
    try {
        if (op==RR_DISPLAY_CLOSE) { session.reset(); p->active=0; return 1; }
        if (op==RR_DISPLAY_OPEN) {
            session.reset();
            auto next=std::make_unique<Presenter>();
            if (!next->init(*p)) return 0;
            session=std::move(next);
            return 1;
        }
        if (!session) return 0;
        if (op==RR_DISPLAY_INPUT) {
            if (!session->factory->IsCurrent() ||
                MonitorFromWindow(session->parent,MONITOR_DEFAULTTONEAREST)!=session->monitor) {
                p->active=0;
                session.reset();
                return -1;
            }
            session->begin(*p);
        } else if (op==RR_DISPLAY_ACQUIRE) session->acquire(*p);
        else if (op==RR_DISPLAY_PRESENT) session->present(*p);
        return 1;
    } catch (const Failure& e) {
        p->log("[display] %s failed (0x%08lx), returning to OpenGL",e.op,e.code);
    } catch (...) {
        p->log("[display] could not prepare display, returning to OpenGL");
    }
    p->active=0;
    session.reset();
    return 0;
}
