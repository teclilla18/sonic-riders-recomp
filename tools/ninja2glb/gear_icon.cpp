// ninja2glb copy: texture format carries the GVR flags byte (palettes) in bits 8-15.
// Model-reading path adapted from the Sonic's Shoes card reader (gear_icon.c).
// File offsets here stay relative to the NGIF base, with no guest pointers.
#include "gear_icon.h"

#if defined(_WIN32) || defined(NINJA2GLB_PORTABLE)  /* the Android app's packaging builds it for the phone */
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <string>

extern "C" int modkit_decode_gx_texture(uint8_t*, const uint8_t*, unsigned, unsigned, unsigned, size_t);

namespace modkit {
namespace {

struct File {
    std::span<const uint8_t> data;
    size_t base = 0;
    size_t model_end = 0;

    std::span<const uint8_t> at(size_t off, size_t size) const {
        if (off > data.size() || size > data.size() - off)
            throw std::runtime_error("truncated racer model");
        return data.subspan(off, size);
    }
    uint8_t u8(size_t off) const { return at(off, 1)[0]; }
    uint16_t be16(size_t off) const {
        auto v = at(off, 2);
        return (v[0] << 8) | v[1];
    }
    uint32_t be32(size_t off) const {
        auto v = at(off, 4);
        return (uint32_t(v[0]) << 24) | (uint32_t(v[1]) << 16) | (v[2] << 8) | v[3];
    }
    uint32_t le32(size_t off) const {
        auto v = at(off, 4);
        return (uint32_t(v[3]) << 24) | (uint32_t(v[2]) << 16) | (v[1] << 8) | v[0];
    }
    float f32(size_t off) const {
        float value = std::bit_cast<float>(be32(off));
        if (!std::isfinite(value)) throw std::runtime_error("nonfinite model value");
        return value;
    }
    size_t ptr(size_t field, size_t length) const {
        size_t off = base + be32(field);
        if (off > model_end || length > model_end - off)
            throw std::runtime_error("invalid model pointer");
        return off;
    }
};

struct Array {
    unsigned count = 0, stride = 0, type = 0;
    size_t offset = 0;

    size_t entry(unsigned index) const {
        if (index >= count) throw std::runtime_error("invalid GX array index");
        return offset + size_t(index) * stride;
    }
};

Array read_array(const File& f, size_t at, std::initializer_list<unsigned> types) {
    unsigned type = f.be16(at), count = f.be16(at + 2);
    if (!count && !type) return {};
    if (type >= types.size() || !types.begin()[type])
        throw std::runtime_error("unsupported GX vertex encoding " + std::to_string(type) +
            " for array with " + std::to_string(types.size()) + " encoding slots");
    unsigned stride = types.begin()[type];
    return {count, stride, type, f.ptr(at + 4, size_t(count) * stride)};
}

struct VertexList {
    Array pos, normal, uv, weights, weight_ranges;
    bool interleaved = false;
};

Vertex read_vertex(const File& f, const VertexList& v, const std::array<unsigned, 12>& indices,
                   const std::vector<int>& palette, int rigid) {
    Vertex out{};
    size_t pos = v.pos.entry(indices[0]);
    out.source_position = uint32_t(pos);
    out.source_encoding = v.interleaved ? 1 : v.pos.type;
    for (size_t k = 0; k < 3; ++k) out.position[k] = (v.pos.type == 1 || v.interleaved) ? f.f32(pos + 4*k) :
        std::ldexp(float(int16_t(f.be16(pos + 2*k))), -2*(int(v.pos.type)-2));
    if (v.normal.count) {
        size_t n = v.normal.entry(indices[1]);
        for (size_t k = 0; k < 3; ++k) {
            if (v.normal.type == 1) out.normal[k] = f.f32(n+4*k);
            else if (v.normal.type == 2) out.normal[k] = int16_t(f.be16(n+2*k)) / 16384.f;
            else out.normal[k] = int8_t(f.u8(n+k)) / 64.f;
        }
    }
    if (v.uv.count) {
        size_t uv = v.uv.entry(indices[4]);
        for (size_t k = 0; k < 2; ++k) out.uv[k] = v.uv.type == 1 ? f.f32(uv + 4*k) :
            int16_t(f.be16(uv + 2*k)) / (v.uv.type == 2 ? 256.f : 1024.f);
    }
    if (rigid >= 0) {
        out.joints[0] = uint16_t(rigid);
        out.weights[0] = 1.0f;
    } else if (v.interleaved) {
        const float weight = f.f32(pos+20);
        if (weight < 0.f || weight > 1.f) throw std::runtime_error("invalid interleaved GX weight");
        for (unsigned k = 0; k < 2; ++k) {
            float amount = k ? 1.f-weight : weight;
            unsigned joint = f.be32(pos+12+4*k);
            if (amount == 0) continue;
            if (joint >= palette.size() || palette[joint] < 0)
                throw std::runtime_error("invalid interleaved GX joint");
            out.joints[k] = uint16_t(palette[joint]);
            out.weights[k] = amount;
        }
        if (out.joints[0] == out.joints[1]) {
            out.weights[0] += out.weights[1];
            out.weights[1] = 0;
            out.joints[1] = 0;
        }
    } else if (v.weights.count && v.weights.type == 8) {
        size_t range = v.weight_ranges.entry(indices[0]);
        unsigned count = f.be16(range), first = f.be16(range+2);
        unsigned used = 0;
        float sum = 0.f;
        for (unsigned i = 0; i < count; ++i) {
            size_t skin = v.weights.entry(first+i);
            unsigned joint = f.be16(skin), weight = f.be16(skin+2);
            if (!weight) continue;
            if (joint >= palette.size() || palette[joint] < 0 || weight > 16384)
                throw std::runtime_error("invalid GX vertex joint or weight");
            unsigned k = 0;
            while (k < used && out.joints[k] != palette[joint]) ++k;
            if (k == out.joints.size()) throw std::runtime_error("more than four GX vertex joints");
            if (k == used) {
                out.joints[k] = uint16_t(palette[joint]);
                ++used;
            }
            out.weights[k] += float(weight);
            sum += float(weight);
        }
        if (!used) throw std::runtime_error("vertex has no GX skin weight");
        for (float& weight : out.weights) weight /= sum;
    } else if (v.weights.count) {
        size_t skin = v.weights.entry(indices[0]);
        unsigned weight = f.be16(skin + 2);
        if (weight > 16384) throw std::runtime_error("invalid GX vertex weight");
        for (size_t k = 0; k < 2; ++k) {
            unsigned joint = f.u8(skin + k);
            unsigned amount = k ? 16384 - weight : weight;
            if (!amount) continue;
            if (joint >= palette.size() || palette[joint] < 0)
                throw std::runtime_error("invalid GX vertex joint");
            out.joints[k] = uint16_t(palette[joint]);
            out.weights[k] = amount / 16384.0f;
        }
        if (out.joints[0] == out.joints[1]) {
            out.weights[0] += out.weights[1];
            out.weights[1] = 0.0f;
            out.joints[1] = 0;
        }
    } else {
        throw std::runtime_error("mesh has neither a rigid joint nor skin weights");
    }
    return out;
}

float dot(Vec3 a, Vec3 b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
Vec3 difference(Vec3 a, Vec3 b) { return {a[0]-b[0], a[1]-b[1], a[2]-b[2]}; }
Vec3 cross(Vec3 a, Vec3 b) {
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
Vec3 unit(Vec3 a) {
    float d = std::sqrt(dot(a, a));
    return {a[0]/d, a[1]/d, a[2]/d};
}

void triangle(Mesh& mesh, Vertex a, Vertex b, Vertex c) {
    Vec3 face = cross(difference(b.position, a.position), difference(c.position, a.position));
    if (dot(face, face) < 1e-16f) return; // repeated vertices between strip segments
    if (dot(face, a.normal) + dot(face, b.normal) + dot(face, c.normal) < 0) {
        std::swap(b, c);
        for (float& n : face) n = -n;
    }
    for (Vertex* vertex : {&a, &b, &c}) {
        vertex->normal = unit(dot(vertex->normal, vertex->normal) > 0 ? vertex->normal : face);
        mesh.vertices.push_back(*vertex);
    }
}

// Same CP descriptor and indexed GX draw path as the card. Direct attributes
// require VAT decoding and are rejected until a supported asset needs them.
void read_display_list(const File& f, size_t start, size_t size, const VertexList& v,
                       const std::vector<int>& palette, int rigid, Mesh& mesh) {
    const size_t end = start + size;
    size_t off = start;
    auto consume = [&](size_t bytes) {
        if (off > end || bytes > end - off) throw std::runtime_error("truncated GX display list");
        size_t begin = off;
        off += bytes;
        return begin;
    };
    uint32_t lo = 0, hi = 0;
    while (off < end) {
        unsigned cmd = f.u8(consume(1));
        if (!cmd) continue;
        if (cmd == 0x08) {
            unsigned reg = f.u8(consume(1));
            uint32_t value = f.be32(consume(4));
            if (reg == 0x50) lo = value;
            if (reg == 0x60) hi = value;
            continue;
        }
        if (cmd == 0x10) {
            size_t words = f.be16(consume(4)) + 1u;
            consume(4 * words);
            continue;
        }
        if (cmd == 0x61 || (cmd >= 0x20 && cmd <= 0x38 && cmd % 8 == 0)) {
            consume(4);
            continue;
        }
        unsigned kind = cmd & 0xf8u;
        if (kind != 0x80 && kind != 0x90 && kind != 0x98 && kind != 0xa0)
            throw std::runtime_error("unsupported GX command");
        unsigned count = f.be16(consume(2));
        unsigned matrices = std::popcount(lo & 0x1ffu);
        std::array<unsigned, 12> format{};
        for (unsigned i = 0; i < 4; ++i) format[i] = (lo >> (9 + 2*i)) & 3u;
        for (unsigned i = 0; i < 8; ++i) format[i+4] = (hi >> (2*i)) & 3u;
        if (std::ranges::find(format, 1) != format.end() || !format[0])
            throw std::runtime_error("unsupported direct GX vertex attributes");
        std::vector<Vertex> verts;
        verts.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            consume(matrices);
            std::array<unsigned, 12> indices{};
            for (size_t k = 0; k < format.size(); ++k) {
                if (format[k] == 2) indices[k] = f.u8(consume(1));
                if (format[k] == 3) indices[k] = f.be16(consume(2));
            }
            verts.push_back(read_vertex(f, v, indices, palette, rigid));
        }
        auto emit = [&](size_t a, size_t b, size_t c) { triangle(mesh, verts[a], verts[b], verts[c]); };
        if (kind == 0x80) {
            for (size_t i = 0; i + 3 < count; i += 4) {
                emit(i, i+1, i+2);
                emit(i, i+2, i+3);
            }
        } else if (kind == 0x90) {
            for (size_t i = 0; i + 2 < count; i += 3) emit(i, i+1, i+2);
        } else if (kind == 0x98) {
            for (size_t i = 0; i + 2 < count; ++i) emit(i+(i&1), i+1-(i&1), i+2);
        } else {
            for (size_t i = 1; i + 1 < count; ++i) emit(0, i, i+1);
        }
    }
}

void read_legacy_strips(const File& f, size_t record, const VertexList& v,
                        const std::vector<int>& palette, int rigid, Mesh& mesh) {
    const unsigned fields = f.be32(record+4), count = f.be32(record+8);
    if ((fields != 1 && fields != 3) || count > 16384)
        throw std::runtime_error("unsupported legacy GX strips");
    const size_t lengths = f.ptr(record+12, size_t(count)*2);
    size_t indices = f.ptr(record+16, 0);
    for (unsigned strip = 0; strip < count; ++strip) {
        unsigned n = f.be16(lengths+2*strip);
        size_t bytes = size_t(n)*2*fields;
        if (bytes > f.model_end-indices) throw std::runtime_error("truncated legacy GX strips");
        std::vector<Vertex> verts;
        verts.reserve(n);
        for (unsigned i = 0; i < n; ++i) {
            std::array<unsigned, 12> attr{};
            size_t index = indices+2*fields*i;
            attr[0] = f.be16(index);
            if (fields == 3) {
                attr[1] = f.be16(index+2);
                attr[4] = f.be16(index+4);
            }
            verts.push_back(read_vertex(f, v, attr, palette, rigid));
        }
        for (size_t i=0; i+2<n; ++i)
            triangle(mesh, verts[i+(i&1)], verts[i+1-(i&1)], verts[i+2]);
        indices += bytes;
    }
}

// Material record (23 words, then 5 words per texture stage): flags, ambient RGB, alpha, diffuse RGB,
// specular RGB, specular power, ..., stages {0x400cXXXX flags, texture, ...}.
// A record that doesn't read cleanly (edited files) gives the plain white default instead of failing the export.
Material read_material(const File& f, size_t material, unsigned textures) try {
    Material out;
    size_t data = f.ptr(material + 4, 4);
    if (data + 23*4 > f.model_end) return out;
    for (size_t k = 0; k < 3; ++k) {
        out.ambient[k] = std::clamp(f.f32(data + 4 + 4*k), 0.f, 1.f);
        out.diffuse[k] = std::clamp(f.f32(data + 20 + 4*k), 0.f, 1.f);
        out.specular[k] = std::clamp(f.f32(data + 32 + 4*k), 0.f, 1.f);
    }
    out.alpha = std::clamp(f.f32(data + 16), 0.f, 1.f);
    out.power = f.f32(data + 44);
    for (size_t at = data + 23*4; at + 8 <= f.model_end && out.stages.size() < 8; at += 20) {
        uint32_t flags = f.be32(at);
        if ((flags & 0xffff0000u) != 0x400c0000u) break;
        int32_t texture = int32_t(f.be32(at + 4));
        if (texture >= 0 && unsigned(texture) < textures) out.stages.push_back({flags, texture});
    }
    return out;
} catch (const std::exception&) {
    return {};
}

int material_texture(const File& f, size_t material) {
    size_t data = f.ptr(material + 4, 4);
    for (size_t i = 0; i < 28 && data + 8 <= f.model_end; ++i, data += 4)
        if (f.be32(data) == 0x400c0101u) return int32_t(f.be32(data + 4));
    return -1;
}

Texture read_texture(const File& f, size_t pos, unsigned index) {
    for (size_t off = pos; off + 24 <= f.data.size(); off += 4) {
        if (f.be32(off) != 0x47434958u || f.be32(off + 8) != index) continue; // GCIX
        size_t hdr = off + 8 + f.le32(off + 4);
        if (hdr < off + 12 || f.be32(hdr) != 0x47565254u) break; // GVRT
        size_t size = f.le32(hdr + 4);
        if (size < 8) break;
        auto bytes = f.at(hdr + 16, size - 8);
        unsigned fmt = f.u8(hdr + 11) | unsigned(f.u8(hdr + 10)) << 8, w = f.be16(hdr + 12), h = f.be16(hdr + 14);
        if (!w || !h || w > 1024 || h > 1024) break;
        Texture tex{w, h, std::vector<uint8_t>(size_t(w) * h * 4)};
        if (modkit_decode_gx_texture(tex.rgba.data(), bytes.data(), fmt, w, h, bytes.size())) return tex;
        break;
    }
    throw std::runtime_error("missing or unsupported GX texture");
}

} // namespace

Model read_racer_model(std::span<const uint8_t> bytes, bool geometry_only) {
    File f{bytes};
    size_t header = 0;
    while (header + 8 <= bytes.size() && f.be32(header) != 0x4e474946u) header += 16; // NGIF
    if (header + 8 > bytes.size()) throw std::runtime_error("no NGIF model in this asset");
    f.base = header + 8 + f.le32(header + 4);
    size_t object_chunk = 0, textures = 0;
    for (size_t off = f.base; off + 8 <= bytes.size();) {
        size_t next = off + 8 + f.le32(off + 4);
        if (next > bytes.size()) throw std::runtime_error("invalid NG chunk size");
        uint32_t type = f.be32(off);
        if (type == 0x4e474f42u && !object_chunk) object_chunk = off; // NGOB
        if (type == 0x4e454e44u) { textures = next; f.model_end = off; break; } // NEND
        off = next;
    }
    if (!object_chunk || !textures) throw std::runtime_error("incomplete NG object");
    size_t obj = f.ptr(object_chunk + 8, 68);
    unsigned nmat = f.be32(obj+16), nvl = f.be32(obj+24), nprim = f.be32(obj+32);
    unsigned nb = f.be32(obj+40), np = f.be32(obj+52), nsub = f.be32(obj+56), nt = f.be32(obj+64);
    if (!nb || nb > 1024 || np > nb || nsub > 64 || nt > 256)
        throw std::runtime_error("unsupported NG object counts");
    size_t mats = f.ptr(obj+20, size_t(nmat)*8), lists = f.ptr(obj+28, size_t(nvl)*8);
    size_t prims = f.ptr(obj+36, size_t(nprim)*8), nodes = f.ptr(obj+48, size_t(nb)*128);
    size_t sub = f.ptr(obj+60, size_t(nsub)*20);

    Model result;
    result.texture_start = textures;
    result.textures.resize(nt);
    if (!geometry_only)
        for (unsigned m = 0; m < nmat; ++m) result.materials.push_back(read_material(f, mats+8*m, nt));
    int gear_node = -1;
    float gear_radius = 0.6f * f.f32(obj+12);
    std::vector<int> palette(np, -1);
    for (unsigned i = 0; i < nb; ++i) {
        size_t node = nodes + i*128;
        int parent = int16_t(f.be16(node+6)), entry = int16_t(f.be16(node+4));
        if (parent < -1 || parent >= int(i) || entry < -1 || entry >= int(np))
            throw std::runtime_error("invalid NG node hierarchy");
        if (entry >= 0) palette[entry] = int(i);
        Matrix inverse{};
        inverse[15] = 1;
        for (size_t r = 0; r < 3; ++r)
            for (size_t c = 0; c < 4; ++c) inverse[4*c+r] = f.f32(node+48+4*(4*r+c));
        Vec3 euler{};
        for (size_t axis = 0; axis < 3; ++axis)
            euler[axis] = int32_t(f.be32(node+24+4*axis)) * (6.28318530718f/65536);
        result.bones.push_back({parent, inverse, euler, f.be32(node)});
    }
    size_t total_vertices = 0;
    for (unsigned s = 0; s < nsub; ++s) {
        size_t group = sub+s*20;
        unsigned count = f.be32(group+4);
        if (count > 1024 || result.meshes.size() + count > 4096)
            throw std::runtime_error("too many NG mesh sets");
        size_t meshes = f.ptr(group+8, size_t(count)*36);
        for (unsigned m = 0; m < count; ++m) {
            size_t dst = meshes + m*36;
            int node = int32_t(f.be32(dst+16)), bone = int32_t(f.be32(dst+20));
            unsigned mat = f.be32(dst+24), vl = f.be32(dst+28), prim = f.be32(dst+32);
            if (node < 0 || node >= int(nb) || bone < -1 || bone >= int(np) ||
                mat >= nmat || vl >= nvl || prim >= nprim)
                throw std::runtime_error("invalid NG mesh references");
            // The stock card reader finds gear by its large, low rigid mesh.
            // Use its visibility node to keep any companion mesh sets together.
            float radius = f.f32(dst+12);
            if (bone >= 0 && radius > gear_radius && f.f32(dst+4) < f.f32(obj+4)) {
                gear_node = node;
                gear_radius = radius;
            }
            int texture = geometry_only ? -1 : material_texture(f, mats+8*mat);
            if (texture < -1 || texture >= int(nt)) throw std::runtime_error("invalid GX texture reference");
            unsigned blend = f.be32(group) & 0xff;
            Mesh& mesh = result.meshes.emplace_back(Mesh{node, texture,
                blend == 2 ? "BLEND" : blend == 4 ? "MASK" : "OPAQUE", false, {}});
            if (!geometry_only) mesh.material = int(mat);
            uint32_t array_type = f.be32(lists+8*vl);
            VertexList v{};
            size_t arrays = f.ptr(lists+8*vl+4, array_type == 0x10000 ? 64 : 56);
            if (array_type == 0x10000) {
                // Wide descriptors use 32-bit fields and optional weights in
                // the position record instead of a separate GX array.
                for (size_t k = 0; k < 4; ++k) {
                    size_t desc = arrays+16*k;
                    unsigned type = f.be32(desc), n = f.be32(desc+4), stride = f.be32(desc+8);
                    if (!type && !n) continue;
                    Array arr{n, stride, 1, f.ptr(desc+12, size_t(n)*stride)};
                    if ((type == 1 && stride == 12) || (type == 1025 && stride == 24)) {
                        v.pos = arr;
                        v.interleaved = type == 1025;
                    } else if (type == 2 && stride == 12) v.normal = arr;
                    else if (type == 32 && stride == 8) v.uv = arr;
                    else throw std::runtime_error("unsupported wide GX descriptor");
                }
            } else {
                v = {read_array(f, arrays, {0, 12, 6, 6, 6, 6, 6, 6, 6, 6, 6}),
                     read_array(f, arrays+8, {0, 12, 6, 3}),
                     read_array(f, arrays+24, {0, 8, 4, 4}),
                     read_array(f, arrays+40, {0, 4, 0, 0, 0, 0, 0, 0, 4}), {}, false};
                if (v.weights.type == 8) {
                    unsigned count = f.be16(arrays+50);
                    v.weight_ranges = {count, 4, 0, f.ptr(arrays+52, size_t(count)*4)};
                }
            }
            bool legacy = f.be32(prims+8*prim) == 0x10000;
            size_t record = f.ptr(prims+8*prim+4, legacy ? 20 : 12);
            int rigid = bone < 0 ? -1 : palette[bone];
            if (legacy) read_legacy_strips(f, record, v, palette, rigid, mesh);
            else {
                size_t size = f.be32(record+8);
                read_display_list(f, f.ptr(record+4, size), size, v, palette, rigid, mesh);
            }
            total_vertices += mesh.vertices.size();
            if (total_vertices > 500000) throw std::runtime_error("too many exported vertices");
        }
    }
    if (!geometry_only) {
        constexpr uint32_t visibility_group = 0x00200000;
        constexpr uint32_t initially_hidden = 0x00400000;
        std::vector<char> side(nb);
        std::vector<bool> drawable(nb);
        for (const auto& mesh : result.meshes) {
            if (mesh.vertices.empty()) continue;
            const bool left = std::ranges::all_of(mesh.vertices, [](const Vertex& v) { return v.position[0] > .18f; });
            const bool right = std::ranges::all_of(mesh.vertices, [](const Vertex& v) { return v.position[0] < -.18f; });
            const char mesh_side = left ? 'L' : right ? 'R' : 0;
            side[mesh.node] = !drawable[mesh.node] || side[mesh.node] == mesh_side ? mesh_side : 0;
            drawable[mesh.node] = true;
        }
        std::vector<std::vector<size_t>> siblings(nb);
        for (size_t n = 0; n < nb; ++n) {
            const auto& bone = result.bones[n];
            if (drawable[n] && bone.parent >= 0 && (bone.flags & visibility_group))
                siblings[bone.parent].push_back(n);
        }
        for (const auto& group : siblings) {
            if (group.size() < 2) continue;
            std::vector<size_t> visible;
            for (size_t n : group)
                if (!(result.bones[n].flags & initially_hidden)) visible.push_back(n);

            // The full-detail stock racers carry six consecutive hand meshes
            // on each wrist. Some packs leave several or all variants marked
            // visible. Use one bind-pose hand in both the viewer and the GLB.
            const char hand = side[group.front()];
            const bool hand_group = hand && group.size() == 6 && group.back()-group.front() == 5 &&
                std::ranges::all_of(group, [&](size_t n) { return side[n] == hand; });
            if (!hand_group && visible.size() != 1) continue;
            size_t primary = hand_group ? group[2] : visible.front();
            if (visible.size() == 1 ||
                (!visible.empty() && std::ranges::find(visible,primary) == visible.end()))
                primary = visible.front();
            for (size_t slot = 0; slot < group.size(); ++slot) {
                for (auto& mesh : result.meshes) {
                    if (mesh.vertices.empty() || mesh.node != int(group[slot])) continue;
                    mesh.hidden = group[slot] != primary;
                    mesh.hand_side = hand_group ? hand : 0;
                    mesh.hand_pose = int(slot)+1;
                }
            }
        }
    }
    // A low branch can contain several smaller rigid parts, such as skates.
    auto branch = [&](int node) {
        while (result.bones[node].parent > 0) node = result.bones[node].parent;
        return node;
    };
    std::vector<float> upper(nb, -1e30f);
    std::vector<size_t> points(nb);
    float bottom = 1e30f, top = -1e30f;
    for (const auto& mesh : result.meshes) {
        int group = branch(mesh.node);
        points[group] += mesh.vertices.size();
        for (const auto& v : mesh.vertices) {
            float y = v.position[1];
            bottom = std::min(bottom, y);
            top = std::max(top, y);
            upper[group] = std::max(upper[group], y);
        }
    }
    const float threshold = bottom + (top-bottom)*.48f;
    int gear_group = gear_node >= 0 ? branch(gear_node) : -1;
    if (gear_group >= 0 && upper[gear_group] > threshold) gear_group = -1;
    if (gear_node < 0) {
        for (size_t i = 1; i < nb; ++i)
            if (points[i] && upper[i] <= threshold &&
                (gear_group < 0 || points[i] > points[gear_group])) gear_group = int(i);
    }
    for (auto& mesh : result.meshes) {
        mesh.gear = gear_group >= 0 ? branch(mesh.node) == gear_group : mesh.node == gear_node;
        result.has_gear |= mesh.gear && !mesh.vertices.empty();
    }
    return result;
}

void read_racer_textures(std::span<const uint8_t> bytes, Model& model) {
    File f{bytes};
    auto load = [&](int texture, bool required) {
        if (texture < 0 || !model.textures[texture].rgba.empty()) return;
        try {
            model.textures[texture] = read_texture(f, model.texture_start, unsigned(texture));
        } catch (const std::exception&) {
            if (required) throw;  // an extra layer the decoder can't read is left out
        }
    };
    for (const auto& mesh : model.meshes) {
        if (mesh.vertices.empty()) continue;
        load(mesh.texture, true);
        if (mesh.material >= 0)  // every stage the material draws with, not only the base
            for (const auto& stage : model.materials[mesh.material].stages) load(stage.texture, false);
    }
}

} // namespace modkit
#endif
