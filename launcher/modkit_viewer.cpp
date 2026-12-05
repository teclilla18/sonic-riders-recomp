#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "modkit_viewer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <vector>

#include "../runtime/src/modkit_preview.h"

namespace modkit_viewer {
namespace {

struct Texture {
    unsigned w, h;
    std::vector<uint8_t> rgba;
};

struct Mesh {
    int texture;
    bool mask;
    std::vector<ModkitPreviewVertex> vertices;
};

struct View {
    std::vector<Texture> textures;
    std::vector<Mesh> meshes;
    std::array<float, 3> center{};
    float radius = 1;
    float yaw = .6f, pitch = .24f, scale = 1;
    bool dirty = true;
    ID3D11Texture2D* target = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
} g_view;

constexpr int Size = 512;
struct Projected { float x, y, z, u, v, light; };
float edge(const Projected& a, const Projected& b, float x, float y) {
    return (x-a.x)*(b.y-a.y) - (y-a.y)*(b.x-a.x);
}

void rasterize(const Projected& a, const Projected& b, const Projected& c, const Texture* tex,
               bool mask, std::vector<uint32_t>& pixels, std::vector<float>& depth) {
    float area = edge(a, b, c.x, c.y);
    if (std::abs(area) < .001f) return;
    int x0 = std::max(0, int(std::floor(std::min({a.x,b.x,c.x}))));
    int y0 = std::max(0, int(std::floor(std::min({a.y,b.y,c.y}))));
    int x1 = std::min(Size-1, int(std::ceil(std::max({a.x,b.x,c.x}))));
    int y1 = std::min(Size-1, int(std::ceil(std::max({a.y,b.y,c.y}))));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float wa = edge(b, c, x + .5f, y + .5f) / area;
            float wb = edge(c, a, x + .5f, y + .5f) / area;
            float wc = 1 - wa - wb;
            if (wa < 0 || wb < 0 || wc < 0) continue;
            size_t i = size_t(y)*Size+x;
            float z = a.z*wa + b.z*wb + c.z*wc;
            if (z <= depth[i]) continue;
            const uint8_t default_px[] = {184,192,207,255};
            const uint8_t* color = default_px;
            if (tex) {
                float u = a.u*wa+b.u*wb+c.u*wc, v = a.v*wa+b.v*wb+c.v*wc;
                unsigned tx = std::min(unsigned((u-std::floor(u))*tex->w), tex->w-1);
                unsigned ty = std::min(unsigned((v-std::floor(v))*tex->h), tex->h-1);
                color = &tex->rgba[4*(size_t(ty)*tex->w+tx)];
            }
            if (mask && color[3] < 128) continue;
            float shade = std::clamp(a.light*wa+b.light*wb+c.light*wc, 0.f, 1.f);
            pixels[i] = 0xff000000u | uint32_t(color[0]*shade) |
                        (uint32_t(color[1]*shade)<<8) | (uint32_t(color[2]*shade)<<16);
            depth[i] = z;
        }
    }
}

template<class T> bool read(std::istream& in, T& obj) {
    return bool(in.read(reinterpret_cast<char*>(&obj), sizeof obj));
}

bool read_preview(std::istream& in, View& model) {
    ModkitPreviewHeader header{};
    if (!read(in, header) || header.magic != MODKIT_PREVIEW_MAGIC || !header.meshes ||
        header.meshes > 4096 || header.textures > MODKIT_MAX_TEXTURES) return false;

    size_t bytes = 0;
    for (unsigned n = 0; n < header.textures; ++n) {
        ModkitPreviewTexture t{};
        if (!read(in, t) || !t.width || t.width > 1024 || !t.height || t.height > 1024) return false;
        size_t size = size_t(t.width)*t.height*4;
        bytes += size;
        if (bytes > 64u*1024u*1024u) return false;
        Texture tex{t.width, t.height, std::vector<uint8_t>(size)};
        if (!in.read(reinterpret_cast<char*>(tex.rgba.data()), size)) return false;
        model.textures.push_back(std::move(tex));
    }

    std::array<float, 3> lo, hi;
    lo.fill(std::numeric_limits<float>::infinity());
    hi.fill(-std::numeric_limits<float>::infinity());
    size_t total = 0;
    for (unsigned n = 0; n < header.meshes; ++n) {
        ModkitPreviewMesh m{};
        if (!read(in, m) || !m.vertices || m.vertices%3 || m.vertices > MODKIT_MAX_VERTICES-total ||
            m.texture < -1 || m.texture >= int(header.textures) || m.alpha > 1) return false;
        total += m.vertices;
        Mesh mesh{m.texture, m.alpha != 0, std::vector<ModkitPreviewVertex>(m.vertices)};
        if (!in.read(reinterpret_cast<char*>(mesh.vertices.data()), m.vertices*sizeof(ModkitPreviewVertex))) return false;
        for (const auto& v : mesh.vertices) {
            for (size_t k = 0; k < 3; ++k) {
                if (!std::isfinite(v.position[k]) || std::abs(v.position[k]) > 1e6f ||
                    !std::isfinite(v.normal[k]) || std::abs(v.normal[k]) > 2.f) return false;
                lo[k] = std::min(lo[k],v.position[k]);
                hi[k] = std::max(hi[k],v.position[k]);
            }
            for (float coord : v.uv)
                if (!std::isfinite(coord) || std::abs(coord) > 1e6f) return false;
        }
        model.meshes.push_back(std::move(mesh));
    }

    float radius_squared = 0;
    for (size_t k = 0; k < 3; ++k) {
        model.center[k] = (lo[k]+hi[k])*.5f;
        float half = (hi[k]-lo[k])*.5f;
        radius_squared += half*half;
    }
    model.radius = std::sqrt(radius_squared);
    return model.radius >= 1e-5f && in.peek() == std::char_traits<char>::eof();
}

} // namespace

bool load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    View model;
    if (!read_preview(in, model)) return false;
    clear();
    g_view = std::move(model);
    return true;
}

void clear() {
    if (g_view.srv) g_view.srv->Release();
    if (g_view.target) g_view.target->Release();
    g_view = {};
}

void reset_camera() {
    g_view.yaw = .6f;
    g_view.pitch = .24f;
    g_view.scale = 1;
    g_view.dirty = true;
}

void orbit(float dx, float dy) {
    g_view.yaw = std::remainder(g_view.yaw + dx*.009f, 6.2831853f);
    g_view.pitch = std::clamp(g_view.pitch + dy*.009f, -1.55f, 1.55f);
    g_view.dirty = true;
}

void zoom(float wheel) {
    g_view.scale = std::clamp(g_view.scale * std::pow(1.12f, wheel), .55f, 2.8f);
    g_view.dirty = true;
}

ID3D11ShaderResourceView* picture(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (g_view.meshes.empty()) return nullptr;
    if (!g_view.target) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = Size;
        desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, &g_view.target))) return nullptr;
        if (FAILED(device->CreateShaderResourceView(g_view.target, nullptr, &g_view.srv))) {
            g_view.target->Release();
            g_view.target = nullptr;
            return nullptr;
        }
    }
    if (!g_view.dirty) return g_view.srv;
    std::vector<uint32_t> pixels(Size*Size);
    std::vector<float> depth(Size*Size, -std::numeric_limits<float>::infinity());
    for (int y = 0; y < Size; ++y) {
        uint32_t t = 12 + 11*y/Size;
        std::fill_n(pixels.begin()+y*Size, Size, 0xff000000u | t | ((t+5)<<8) | ((t+15)<<16));
    }
    float cy = std::cos(g_view.yaw), sy = std::sin(g_view.yaw);
    float cp = std::cos(g_view.pitch), sp = std::sin(g_view.pitch);
    float zoom_factor = Size*.51f*g_view.scale/g_view.radius;
    auto project = [&](const ModkitPreviewVertex& in) {
        float x = in.position[0]-g_view.center[0];
        float y = in.position[1]-g_view.center[1];
        float z = in.position[2]-g_view.center[2];
        float rz = -sy*x+cy*z;
        float nz = -sy*in.normal[0]+cy*in.normal[2];
        float light = .70f + .30f*std::abs(sp*in.normal[1]+cp*nz);
        return Projected{Size*.5f+(cy*x+sy*z)*zoom_factor, Size*.5f-(cp*y-sp*rz)*zoom_factor,
                         sp*y+cp*rz, in.uv[0], in.uv[1], light};
    };
    for (const Mesh& m : g_view.meshes) {
        const Texture* tex = m.texture < 0 ? nullptr : &g_view.textures[m.texture];
        for (size_t i = 0; i < m.vertices.size(); i += 3)
            rasterize(project(m.vertices[i]), project(m.vertices[i+1]), project(m.vertices[i+2]),
                      tex, m.mask, pixels, depth);
    }
    context->UpdateSubresource(g_view.target, 0, nullptr, pixels.data(), Size*4, 0);
    g_view.dirty = false;
    return g_view.srv;
}

}
