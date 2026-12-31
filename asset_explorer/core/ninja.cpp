#include "ninja.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ex {
namespace {
constexpr float kTau = 6.28318530718f;

struct Lists {  // one vertex list: GX arrays
    struct Array {
        unsigned count = 0, stride = 0, type = 0;
        size_t offset = 0;
        size_t entry(unsigned i) const { if (i >= count) throw Bad("a vertex index is out of range"); return offset + size_t(i) * stride; }
    } pos, normal, colour, uv, uv2, weight, range;
    bool interleaved = false;
};

Lists::Array array16(View f, size_t base, size_t at, std::initializer_list<unsigned> strides, const char* what) {
    unsigned type = f.u16(at) & 0xff, count = f.u16(at + 2);  // face shapes set a bit above the type
    if (!count) return {};
    if (type >= strides.size() || !strides.begin()[type]) throw Bad(fmt("unknown %s encoding %u", what, type));
    unsigned s = strides.begin()[type];
    size_t o = base + f.u32(at + 4);
    f.at(o, size_t(count) * s);
    return {count, s, type, o};
}

Lists read_lists(View f, size_t base, size_t record) {
    Lists v;
    uint32_t kind = f.u32(record);
    size_t a = base + f.u32(record + 4);
    if (kind == 0x10000) {
        for (size_t k = 0; k < 4; ++k) {
            size_t d = a + 16 * k;
            unsigned type = f.u32(d), n = f.u32(d + 4), stride = f.u32(d + 8);
            if (!type || !n) continue;
            size_t o = base + f.u32(d + 12);
            if (stride > 256 || n > 0x100000) throw Bad("unknown vertex list");
            f.at(o, size_t(n) * stride);
            Lists::Array arr{n, stride, 1, o};
            if ((type == 1 && stride == 12) || (type == 1025 && stride == 24)) { v.pos = arr; v.interleaved = type == 1025; }
            else if (type == 2 && stride == 12) v.normal = arr;
            else if (type == 32 && stride == 8) v.uv = arr;
            else throw Bad("unknown vertex list");
        }
    } else {
        v.pos = array16(f, base, a, {0, 12, 6, 6, 6, 6, 6, 6, 6, 6, 6}, "position");
        v.normal = array16(f, base, a + 8, {0, 12, 6, 3}, "normal");
        v.colour = array16(f, base, a + 16, {0, 4}, "colour");
        v.uv = array16(f, base, a + 24, {0, 8, 4, 4}, "texture position");
        v.uv2 = array16(f, base, a + 32, {0, 8, 4, 4}, "texture position");
        v.weight = array16(f, base, a + 40, {0, 4, 0, 0, 0, 0, 0, 0, 4}, "weight");
        if (v.weight.type == 8) {
            unsigned n = f.u16(a + 50);
            size_t o = base + f.u32(a + 52);
            f.at(o, size_t(n) * 4);
            v.range = {n, 4, 0, o};
        }
    }
    if (!v.pos.count) throw Bad("a mesh without points");
    return v;
}

Vec3 read_position(View f, const Lists& v, unsigned i) {
    size_t p = v.pos.entry(i);
    Vec3 out;
    for (size_t k = 0; k < 3; ++k) {
        out[k] = v.pos.type == 1 || v.interleaved ? f.f32(p + 4 * k) : std::ldexp(float(f.s16(p + 2 * k)), -2 * (int(v.pos.type) - 2));
        if (!std::isfinite(out[k])) throw Bad("a point is not a number");
    }
    return out;
}
std::array<float, 2> read_uv(View f, const Lists::Array& a, unsigned i) {
    size_t p = a.entry(i);
    std::array<float, 2> out;
    for (size_t k = 0; k < 2; ++k) {
        out[k] = a.type == 1 ? f.f32(p + 4 * k) : f.s16(p + 2 * k) / (a.type == 2 ? 256.f : 1024.f);
        if (!std::isfinite(out[k])) out[k] = 0;
    }
    return out;
}

using Attr = std::array<unsigned, 12>;  // position, normal, colour 0/1, texture 0-7

Vertex read_vertex(View f, const Lists& v, const Attr& ix, const std::vector<int>& palette, int rigid) {
    Vertex o;
    o.position = read_position(f, v, ix[0]);
    o.source = ix[0];
    if (v.normal.count) {
        size_t p = v.normal.entry(ix[1]);
        for (size_t k = 0; k < 3; ++k) {
            o.normal[k] = v.normal.type == 1 ? f.f32(p + 4 * k) : v.normal.type == 2 ? f.s16(p + 2 * k) / 16384.f : int8_t(f.u8(p + k)) / 64.f;
            if (!std::isfinite(o.normal[k])) o.normal[k] = 0;
        }
    }
    if (v.colour.count) { size_t p = v.colour.entry(ix[2]); for (size_t k = 0; k < 4; ++k) o.colour[k] = f.u8(p + k); }
    if (v.uv.count) o.uv = read_uv(f, v.uv, ix[4]);
    if (v.uv2.count) o.uv2 = read_uv(f, v.uv2, ix[5]);
    unsigned used = 0;
    auto add = [&](unsigned joint, float amount) {
        if (amount <= 0) return;
        if (joint >= palette.size() || palette[joint] < 0) throw Bad("a point hangs on a bone that isn't there");
        unsigned k = 0;
        while (k < used && o.joints[k] != palette[joint]) ++k;
        if (k == 4) return;  // glTF holds four; the rest are evened out below
        if (k == used) { o.joints[k] = uint16_t(palette[joint]); ++used; }
        o.weights[k] += amount;
    };
    if (rigid >= 0) { o.joints[0] = uint16_t(rigid); o.weights[0] = 1; return o; }
    if (v.interleaved) {
        size_t p = v.pos.entry(ix[0]);
        float w = f.f32(p + 20);
        if (!(w >= 0 && w <= 1)) throw Bad("a bone weight is out of range");
        add(f.u32(p + 12), w); add(f.u32(p + 16), 1 - w);
    } else if (v.weight.type == 8) {
        size_t r = v.range.entry(ix[0]);
        unsigned n = f.u16(r), first = f.u16(r + 2);
        for (unsigned i = 0; i < n; ++i) { size_t p = v.weight.entry(first + i); add(f.u16(p), f.u16(p + 2) / 16384.f); }
    } else if (v.weight.count) {
        size_t p = v.weight.entry(ix[0]);
        unsigned w = f.u16(p + 2);
        if (w > 16384) throw Bad("a bone weight is out of range");
        add(f.u8(p), w / 16384.f); add(f.u8(p + 1), (16384 - w) / 16384.f);
    }
    float sum = o.weights[0] + o.weights[1] + o.weights[2] + o.weights[3];
    if (!(sum > 0)) { o.joints = {}; o.weights = {1, 0, 0, 0}; } else for (auto& w : o.weights) w /= sum;
    return o;
}

struct VertexHash {
    size_t operator()(const Vertex& v) const { return size_t(Hash().add(View(reinterpret_cast<const uint8_t*>(&v), offsetof(Vertex, source) + 4)).a); }
};
struct Builder {
    Mesh& mesh;
    std::unordered_map<Vertex, uint32_t, VertexHash> seen;
    void triangle(const Vertex& a, const Vertex& b, const Vertex& c) {
        Vec3 u, w;
        for (size_t k = 0; k < 3; ++k) { u[k] = b.position[k] - a.position[k]; w[k] = c.position[k] - a.position[k]; }
        Vec3 face{u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
        float len = std::sqrt(face[0] * face[0] + face[1] * face[1] + face[2] * face[2]);
        if (!(len > 1e-10f)) return;  // repeated points that join strips
        bool flip = true;             // GX draws clockwise fronts; glTF wants counter-clockwise
        if (mesh.has_normal) {
            float d = 0;
            for (size_t k = 0; k < 3; ++k) d += face[k] * (a.normal[k] + b.normal[k] + c.normal[k]);
            flip = d < 0;
        }
        const Vertex* v[3]{&a, flip ? &c : &b, flip ? &b : &c};
        for (auto* p : v) {
            Vertex t = *p;
            if (mesh.has_normal) {
                float l = std::sqrt(t.normal[0] * t.normal[0] + t.normal[1] * t.normal[1] + t.normal[2] * t.normal[2]);
                for (size_t k = 0; k < 3; ++k) t.normal[k] = l > 1e-6f ? t.normal[k] / l : (flip ? -face[k] : face[k]) / len;
            }
            auto [it, fresh] = seen.try_emplace(t, uint32_t(mesh.vertices.size()));
            if (fresh) mesh.vertices.push_back(t);
            mesh.indices.push_back(it->second);
        }
    }
    void primitive(unsigned kind, const std::vector<Vertex>& v) {
        size_t n = v.size();
        if (kind == 0x80) for (size_t i = 0; i + 3 < n; i += 4) { triangle(v[i], v[i + 1], v[i + 2]); triangle(v[i], v[i + 2], v[i + 3]); }
        else if (kind == 0x90) for (size_t i = 0; i + 2 < n; i += 3) triangle(v[i], v[i + 1], v[i + 2]);
        else if (kind == 0x98) for (size_t i = 0; i + 2 < n; ++i) triangle(v[i + (i & 1)], v[i + 1 - (i & 1)], v[i + 2]);
        else if (kind == 0xa0) for (size_t i = 1; i + 1 < n; ++i) triangle(v[0], v[i], v[i + 1]);
    }
};

void display_list(View f, size_t at, size_t size, const Lists& v, const std::vector<int>& palette, int rigid, Builder& out) {
    View d = f.sub(at, size);
    uint32_t lo = 0, hi = 0;
    std::vector<Vertex> verts;
    for (size_t p = 0; p < d.n;) {
        unsigned cmd = d.u8(p++);
        if (!cmd) continue;
        if (cmd == 0x08) { unsigned r = d.u8(p); if (r == 0x50) lo = d.u32(p + 1); if (r == 0x60) hi = d.u32(p + 1); p += 5; continue; }
        if (cmd == 0x10) { p += 4 + 4 * (d.u16(p) + 1u); continue; }
        if (cmd == 0x61 || (cmd >= 0x20 && cmd <= 0x38 && cmd % 8 == 0)) { p += 4; continue; }
        unsigned kind = cmd & 0xf8u;
        if (kind != 0x80 && kind != 0x90 && kind != 0x98 && kind != 0xa0) throw Bad(fmt("unknown drawing command %02X", cmd));
        unsigned count = d.u16(p), extra = unsigned(std::popcount(lo & 0x1ffu));
        p += 2;
        Attr form{};
        for (unsigned i = 0; i < 4; ++i) form[i] = lo >> (9 + 2 * i) & 3;
        for (unsigned i = 0; i < 8; ++i) form[i + 4] = hi >> (2 * i) & 3;
        for (unsigned x : form) if (x == 1) throw Bad("unknown vertex layout");
        if (!form[0]) throw Bad("unknown vertex layout");
        verts.clear();
        for (unsigned i = 0; i < count; ++i) {
            p += extra;
            Attr ix{};
            for (size_t k = 0; k < form.size(); ++k) {
                if (form[k] == 2) ix[k] = d.u8(p++);
                if (form[k] == 3) { ix[k] = d.u16(p); p += 2; }
            }
            verts.push_back(read_vertex(f, v, ix, palette, rigid));
        }
        out.primitive(kind, verts);
    }
}

void old_strips(View f, size_t base, size_t rec, const Lists& v, const std::vector<int>& palette, int rigid, Builder& out) {
    unsigned what = f.u32(rec + 4), count = f.u32(rec + 8);
    if (count > 65536 || what < 1 || what > 3) throw Bad("unknown strip layout");
    unsigned fields = what;  // 1: one index; 2: position, normal; 3: position, normal, texture
    size_t len = base + f.u32(rec + 12), p = base + f.u32(rec + 16);
    std::vector<Vertex> verts;
    for (unsigned s = 0; s < count; ++s) {
        unsigned n = f.u16(len + 2 * size_t(s));
        verts.clear();
        for (unsigned i = 0; i < n; ++i, p += 2 * fields) {
            Attr ix{};
            ix[0] = f.u16(p);
            if (fields > 1) ix[1] = f.u16(p + 2);
            if (fields > 2) ix[4] = f.u16(p + 4);
            verts.push_back(read_vertex(f, v, ix, palette, rigid));
        }
        out.primitive(0x98, verts);
    }
}

Material read_material(View f, size_t base, size_t rec, unsigned textures) {
    Material m;
    uint32_t kind = f.u32(rec);
    size_t d = base + f.u32(rec + 4);
    if (d + 92 > f.n) return m;
    auto unit = [&](size_t o) { float v = f.f32(o); return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; };
    m.flags = f.u32(d);
    for (size_t k = 0; k < 3; ++k) { m.ambient[k] = unit(d + 4 + 4 * k); m.diffuse[k] = unit(d + 20 + 4 * k); m.specular[k] = unit(d + 32 + 4 * k); }
    m.alpha = unit(d + 16);
    m.power = f.f32(d + 44);
    if (!std::isfinite(m.power)) m.power = 0;
    m.src = f.u32(d + 56); m.dst = f.u32(d + 60);
    int stages = std::max(0, std::popcount(kind) - 17);  // 1FFFF: none, 3FFFF: one, 7FFFF: two ...
    for (int i = 0; i < stages && i < 8; ++i) {
        size_t s = d + 92 + 20 * size_t(i);
        if (s + 20 > f.n) break;
        uint32_t t = f.u32(s + 4);
        if (t < textures) m.stages.push_back({f.u32(s), int(t)});
    }
    return m;
}

// Racers carry several hands on each wrist (and other parts that take turns); show the one the game starts with.
void hide_alternatives(Model& m) {
    size_t nb = m.bones.size();
    std::vector<char> side(nb);
    std::vector<bool> drawn(nb);
    for (auto& x : m.meshes) {
        if (x.vertices.empty()) continue;
        bool l = std::all_of(x.vertices.begin(), x.vertices.end(), [](auto& v) { return v.position[0] > .18f; });
        bool r = std::all_of(x.vertices.begin(), x.vertices.end(), [](auto& v) { return v.position[0] < -.18f; });
        char s = l ? 'L' : r ? 'R' : 0;
        size_t n = size_t(x.node);
        side[n] = !drawn[n] || side[n] == s ? s : 0;
        drawn[n] = true;
    }
    std::vector<std::vector<size_t>> groups(nb);
    for (size_t n = 0; n < nb; ++n)
        if (drawn[n] && m.bones[n].parent >= 0 && (m.bones[n].flags & 0x00200000u)) groups[size_t(m.bones[n].parent)].push_back(n);
    for (auto& g : groups) {
        if (g.size() < 2) continue;
        std::vector<size_t> shown;
        for (size_t n : g) if (!(m.bones[n].flags & 0x00400000u)) shown.push_back(n);
        char s = side[g[0]];
        bool hand = s && g.size() == 6 && g.back() - g.front() == 5 && std::all_of(g.begin(), g.end(), [&](size_t n) { return side[n] == s; });
        if (!hand && shown.size() != 1) {
            // story scene actors: several heads and eye sets in a row; the first of each row is the normal one
            if (nb >= 40)
                for (size_t a = 0; a < g.size();) {
                    size_t b = a + 1;
                    while (b < g.size() && g[b] == g[b - 1] + 1 && m.bones[g[b]].flags == m.bones[g[a]].flags) ++b;
                    for (auto& x : m.meshes) for (size_t k = a + 1; k < b; ++k) if (size_t(x.node) == g[k]) x.hidden = true;
                    a = b;
                }
            continue;
        }
        size_t pick = hand ? g[2] : shown[0];
        if (shown.size() == 1 || (!shown.empty() && std::find(shown.begin(), shown.end(), pick) == shown.end())) pick = shown[0];
        for (auto& x : m.meshes)
            if (std::find(g.begin(), g.end(), size_t(x.node)) != g.end()) x.hidden = size_t(x.node) != pick;
    }
}
}  // namespace

Chunks read_chunks(View f) {
    if (!f.is(0, "NGIF")) throw Bad("not a model or animation file");
    Chunks c;
    c.base = 8 + size_t(f.le32(4));
    for (size_t p = c.base; p + 8 <= f.n;) {
        std::string tag(reinterpret_cast<const char*>(f.at(p, 4)), 4);
        if (tag[0] != 'N') break;
        size_t s = f.le32(p + 4);
        c.at.emplace(tag, p);
        if (tag == "NFN0" && p + 16 < f.n) c.name = f.text(p + 16, std::min<size_t>(s, 120));
        if (tag == "NEND" || s > f.n - p - 8) break;
        p += 8 + s;
    }
    return c;
}

Model read_model(View f) {
    Chunks c = read_chunks(f);
    if (!c.has("NGOB")) throw Bad("no model in this file");
    Model m;
    m.name = c.name;
    const size_t base = c.base, obj = base + f.u32(c.at["NGOB"] + 8);
    if (c.has("NGTL")) {
        size_t l = base + f.u32(c.at["NGTL"] + 8);
        uint32_t n = f.u32(l);
        if (n > 1024) throw Bad("the texture list is damaged");
        for (uint32_t i = 0; i < n; ++i) {
            std::string s = f.text(base + f.u32(base + f.u32(l + 4) + 20 * size_t(i) + 4), 120);
            size_t dot = s.rfind('.');
            m.textures.push_back(dot == std::string::npos ? s : s.substr(0, dot));
        }
    }
    unsigned nmat = f.u32(obj + 16), nvl = f.u32(obj + 24), nprim = f.u32(obj + 32), nb = f.u32(obj + 40), np = f.u32(obj + 52), nsub = f.u32(obj + 56);
    unsigned nt = f.u32(obj + 64);
    if (!nb || nb > 4096 || np > nb || nsub > 256 || nmat > 8192 || nvl > 8192 || nprim > 65536 || nt > 1024) throw Bad("the model's counts are not possible");
    size_t mats = base + f.u32(obj + 20), lists = base + f.u32(obj + 28), prims = base + f.u32(obj + 36), nodes = base + f.u32(obj + 48), sub = base + f.u32(obj + 60);
    m.texture_count = nt;
    for (unsigned i = 0; i < nmat; ++i) m.materials.push_back(read_material(f, base, mats + 8 * size_t(i), 1024));
    std::vector<int> palette(np, -1);
    for (unsigned i = 0; i < nb; ++i) {
        size_t n = nodes + 128 * size_t(i);
        int entry = f.s16(n + 4), parent = f.s16(n + 6);
        if (parent < -1 || parent >= int(i) || entry < -1 || entry >= int(np)) throw Bad("the skeleton is damaged");
        if (entry >= 0) palette[size_t(entry)] = int(i);
        Bone b{parent, {}, {}, f.u32(n)};
        b.inverse_bind[15] = 1;
        for (size_t r = 0; r < 3; ++r) for (size_t k = 0; k < 4; ++k) {
            float v = f.f32(n + 48 + 4 * (4 * r + k));
            if (!std::isfinite(v)) throw Bad("the skeleton is damaged");
            b.inverse_bind[4 * k + r] = v;
        }
        for (size_t k = 0; k < 3; ++k) b.euler[k] = float(int32_t(f.u32(n + 24 + 4 * k))) * (kTau / 65536);
        m.bones.push_back(b);
    }
    std::vector<Lists> vl;
    for (unsigned i = 0; i < nvl; ++i) { vl.push_back(read_lists(f, base, lists + 8 * size_t(i))); m.list_sizes.push_back(vl.back().pos.count); }
    size_t total = 0;
    for (unsigned s = 0; s < nsub; ++s) {
        size_t g = sub + 20 * size_t(s);
        unsigned count = f.u32(g + 4);
        size_t sets = base + f.u32(g + 8);
        if (count > 65536) throw Bad("the model's counts are not possible");
        for (unsigned i = 0; i < count; ++i) {
            size_t d = sets + 36 * size_t(i);
            int node = int(f.u32(d + 16)), bone = int(f.u32(d + 20));
            unsigned mat = f.u32(d + 24), l = f.u32(d + 28), prim = f.u32(d + 32);
            if (node < 0 || node >= int(nb) || bone < -1 || bone >= int(np) || mat >= nmat || l >= nvl || prim >= nprim) throw Bad("a mesh points at something that isn't there");
            Mesh x;
            x.node = node; x.material = int(mat); x.list = int(l); x.blend = f.u32(g) & 0xff;
            const Lists& v = vl[l];
            x.has_normal = v.normal.count; x.has_uv = v.uv.count; x.has_uv2 = v.uv2.count; x.has_colour = v.colour.count;
            int rigid = bone >= 0 ? palette[size_t(bone)] : v.interleaved || v.weight.count ? -1 : node;
            x.weighted = rigid < 0;
            Builder out{x, {}};
            size_t pr = prims + 8 * size_t(prim), rec = base + f.u32(pr + 4);
            if (f.u32(pr) == 0x10000) old_strips(f, base, rec, v, palette, rigid, out);
            else display_list(f, base + f.u32(rec + 4), f.u32(rec + 8), v, palette, rigid, out);
            total += x.indices.size();
            if (total > 30000000) throw Bad("the model is too big to be real");
            m.meshes.push_back(std::move(x));
        }
    }
    hide_alternatives(m);
    return m;
}

void read_shapes(View f, Model& m) {
    Chunks c = read_chunks(f);
    if (!c.has("NGMT")) throw Bad("no face shapes in this file");
    size_t base = c.base, h = base + f.u32(c.at["NGMT"] + 8);
    unsigned n = f.u32(h);
    size_t p = base + f.u32(h + 4);
    if (n > 1024) throw Bad("the face shapes are damaged");
    for (unsigned i = 0; i < n; ++i) {
        unsigned k = f.u32(p + 8 * size_t(i));
        size_t l = base + f.u32(p + 8 * size_t(i) + 4);
        if (k != m.list_sizes.size()) throw Bad("the face shapes belong to another model");
        Shape s;
        for (unsigned j = 0; j < k; ++j) {
            size_t rec = l + 8 * size_t(j);
            std::vector<Vec3> pts;
            if (f.u32(rec + 4) && f.u32(rec)) {
                Lists v = read_lists(f, base, rec);
                if (v.pos.count == m.list_sizes[j]) for (unsigned q = 0; q < v.pos.count; ++q) pts.push_back(read_position(f, v, q));
            }
            s.positions.push_back(std::move(pts));
        }
        m.shapes.push_back(std::move(s));
    }
}

// ------------------------------------------------------------------ motions
Quat Track::at(float f) const {
    auto e = std::upper_bound(keys.begin(), keys.end(), f, [](float x, const Key& k) { return x < k.frame; });
    if (e == keys.begin()) return e->value;
    const Key& a = e[-1];
    if (e == keys.end() || (interpolation & 0xffff) == 4) return a.value;
    float t = (f - a.frame) / (e->frame - a.frame);
    Quat b = e->value, o{};
    if (curved) {  // find the place on the curve where its time is f, then take its value
        float x0 = a.frame, x1 = x0 + a.handle[2], x3 = e->frame, x2 = x3 + e->handle[0], y0 = a.value[0], y1 = y0 + a.handle[3], y3 = b[0], y2 = y3 + e->handle[1];
        float lo = 0, hi = 1, u = t;
        auto bez = [](float p, float q, float r, float s, float k) { float j = 1 - k; return j * j * j * p + 3 * j * j * k * q + 3 * j * k * k * r + k * k * k * s; };
        for (int i = 0; i < 24; ++i) { u = (lo + hi) / 2; (bez(x0, x1, x2, x3, u) < f ? lo : hi) = u; }
        o[0] = bez(y0, y1, y2, y3, u);
        return o;
    }
    if (mask == 0x4000) {
        float d = 0;
        for (size_t i = 0; i < 4; ++i) d += a.value[i] * b[i];
        for (size_t i = 0; i < 4; ++i) o[i] = std::lerp(a.value[i], d < 0 ? -b[i] : b[i], t);
        return o;
    }
    for (size_t i = 0; i < 4; ++i) {
        float d = b[i] - a.value[i];
        if (mask & 0x3800) d = std::remainder(d, kTau);
        o[i] = a.value[i] + d * t;
    }
    return o;
}

static Motion motion_at(View f, size_t base, size_t chunk, bool nodes) {
    size_t h = base + f.u32(chunk + 8);
    Motion m;
    m.type = f.u32(h); m.first = f.f32(h + 4); m.last = f.f32(h + 8);
    uint32_t n = f.u32(h + 12);
    size_t start = base + f.u32(h + 16);
    m.rate = f.f32(h + 20);
    if (!(m.rate >= 1 && m.rate <= 240)) m.rate = 30;
    if (!std::isfinite(m.first) || !std::isfinite(m.last) || m.last < m.first || m.last - m.first > 200000 || n > 65536) throw Bad("the animation's header is damaged");
    for (uint32_t i = 0; i < n; ++i) {
        size_t s = start + 40 * size_t(i);
        Track t;
        t.flags = f.u32(s); t.interpolation = f.u32(s + 4); t.id = f.u32(s + 8); t.start = f.f32(s + 12); t.end = f.f32(s + 16);
        unsigned keys = f.u32(s + 28), stride = f.u32(s + 32);
        size_t p = base + f.u32(s + 36);
        t.mask = nodes ? t.flags & 0x3ff00 : 0;
        unsigned fs = (t.flags & 3) == 1 ? 4 : (t.flags & 3) == 2 ? 2 : 0, vk = t.flags & 0x1c, vs = vk == 16 ? 2 : 4;
        t.curved = stride == fs + 20 && (t.interpolation & 0xffff) == 0x10;
        if (!fs || stride <= fs || (stride > fs + 16 && !t.curved) || keys > 200000) throw Bad("an animation track of an unknown kind");
        t.axes = t.curved ? 1 : (stride - fs) / vs;
        if (t.axes > 4 || !t.axes) throw Bad("an animation track of an unknown kind");
        if (nodes && t.mask && t.axes != (t.mask == 0x4000 ? 4u : unsigned(std::popcount(t.mask)))) throw Bad("an animation track of an unknown kind");
        f.at(p, size_t(stride) * keys);
        for (unsigned k = 0; k < keys; ++k, p += stride) {
            Key v{fs == 4 ? f.f32(p) : float(f.s16(p)), {}};
            if (!std::isfinite(v.frame)) throw Bad("an animation track is damaged");
            if (k && v.frame < t.keys.back().frame) { ++m.stray; continue; }
            for (unsigned j = 0; j < t.axes; ++j) {
                size_t o = p + fs + j * vs;
                if (nodes && (t.flags & 0x100000u) && vs == 4) { v.value[j] = f.u32(o) ? 1.f : 0.f; continue; }  // hide this part: yes / no
                v.value[j] = vs == 2 ? f.s16(o) * (kTau / 65536) : vk == 8 ? float(int32_t(f.u32(o))) * (kTau / 65536) : f.f32(o);
                if (!std::isfinite(v.value[j])) { if (nodes && t.mask) throw Bad(fmt("an animation track is damaged (value %u of key %u, flags %08X)", j, k, t.flags)); v.value[j] = 0; }
            }
            if (t.curved)
                for (unsigned j = 0; j < 4; ++j) {
                    size_t o = p + fs + 4 + 4 * j;
                    float h = f.f32(o);
                    if (vk == 8 && (j & 1)) h = float(int32_t(f.u32(o))) * (kTau / 65536);
                    v.handle[j] = std::isfinite(h) ? h : 0;
                }
            if (k && v.frame == t.keys.back().frame) t.keys.back() = v; else t.keys.push_back(v);
        }
        m.max_id = std::max(m.max_id, int(t.id & 0xffff));
        m.tracks.push_back(std::move(t));
    }
    return m;
}

Motion read_motion(View f, const char* chunk) {
    Chunks c = read_chunks(f);
    if (!c.has(chunk)) throw Bad("no animation in this file");
    Motion m = motion_at(f, c.base, c.at[chunk], !std::strcmp(chunk, "NGMO"));
    m.name = c.name;
    size_t dot = m.name.rfind('.');
    if (dot != std::string::npos) m.name.resize(dot);
    return m;
}

std::string motion_json(View f) {
    Chunks c = read_chunks(f);
    std::string o = "{\n  \"original_name\": " + json_text(c.name);
    if (c.has("NGCA")) {
        size_t h = c.base + f.u32(c.at["NGCA"] + 8);
        o += fmt(",\n  \"camera\": {\"type\": \"0x%08X\", \"values\": [", f.u32(h));
        size_t d = c.base + f.u32(h + 4);
        for (size_t i = 0; i < 12 && d + 4 * i + 4 <= std::min(f.n, h); ++i) {  // the camera's own block lies before its header
            float v = f.f32(d + 4 * i);
            o += fmt("%s%.7g", i ? ", " : "", std::isfinite(v) ? v : 0.f);
        }
        o += "]}";
    }
    struct { const char *tag, *name; } kinds[]{{"NGMO", "node_motion"}, {"NGMA", "material_motion"}, {"NGMM", "shape_motion"}, {"NGMC", "camera_motion"}, {"NGML", "light_motion"}};
    for (auto& k : kinds) {
        if (!c.has(k.tag)) continue;
        Motion m = motion_at(f, c.base, c.at[k.tag], !std::strcmp(k.tag, "NGMO"));
        o += fmt(",\n  \"%s\": {\"first_frame\": %.7g, \"last_frame\": %.7g, \"frames_per_second\": %.7g, \"tracks\": [", k.name, m.first, m.last, m.rate);
        for (size_t i = 0; i < m.tracks.size(); ++i) {
            const Track& t = m.tracks[i];
            o += fmt("%s\n    {\"target\": %u, \"part\": %u, \"flags\": \"0x%08X\", \"curved\": %s, \"keys\": [", i ? "," : "", t.id & 0xffff, t.id >> 16, t.flags, t.curved ? "true" : "false");
            for (size_t q = 0; q < t.keys.size(); ++q) {
                o += fmt("%s[%.7g", q ? "," : "", t.keys[q].frame);
                for (unsigned j = 0; j < t.axes; ++j) o += fmt(",%.7g", t.keys[q].value[j]);
                if (t.curved) for (float h : t.keys[q].handle) o += fmt(",%.7g", h);
                o += "]";
            }
            o += "]}";
        }
        o += "]}";
    }
    return o + "\n}\n";
}
}
