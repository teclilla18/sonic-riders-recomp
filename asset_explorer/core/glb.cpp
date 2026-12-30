#include <algorithm>
#include <cmath>
#include <set>

#include "ninja.h"

namespace ex {
namespace {
float dot(Quat a, Quat b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; }
Quat normalized(Quat q) {
    float l = std::sqrt(dot(q, q));
    if (!(l > 1e-8f) || !std::isfinite(l)) return {0, 0, 0, 1};
    for (auto& x : q) x /= l;
    return q;
}
Quat qmul(Quat a, Quat b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
Quat euler(Vec3 a, const std::array<int, 3>& order) {
    Quat o{0, 0, 0, 1};
    for (int k : order) {
        Quat s{0, 0, 0, std::cos(a[size_t(k)] * .5f)};
        s[size_t(k)] = std::sin(a[size_t(k)] * .5f);
        o = qmul(s, o);
    }
    return normalized(o);
}
Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix o{};
    for (size_t c = 0; c < 4; ++c) for (size_t r = 0; r < 4; ++r) for (size_t k = 0; k < 4; ++k) o[4 * c + r] += a[4 * k + r] * b[4 * c + k];
    return o;
}
Matrix inverse(const Matrix& a) {
    double d = double(a[0]) * (double(a[5]) * a[10] - double(a[6]) * a[9]) - double(a[4]) * (double(a[1]) * a[10] - double(a[2]) * a[9]) + double(a[8]) * (double(a[1]) * a[6] - double(a[2]) * a[5]);
    if (!std::isfinite(d) || std::abs(d) < 1e-20) { Matrix i{}; i[0] = i[5] = i[10] = i[15] = 1; return i; }
    auto q = [&](int w, int x, int y, int z) { return float((double(a[size_t(w)]) * a[size_t(x)] - double(a[size_t(y)]) * a[size_t(z)]) / d); };
    Matrix m{q(5, 10, 6, 9), q(2, 9, 1, 10), q(1, 6, 2, 5), 0, q(6, 8, 4, 10), q(0, 10, 2, 8), q(2, 4, 0, 6), 0, q(4, 9, 5, 8), q(1, 8, 0, 9), q(0, 5, 1, 4), 0, 0, 0, 0, 1};
    for (size_t r = 0; r < 3; ++r) m[12 + r] = -(m[r] * a[12] + m[4 + r] * a[13] + m[8 + r] * a[14]);
    return m;
}
Pose pose_of(const Matrix& m) {
    Pose p;
    p.t = {m[12], m[13], m[14]};
    Matrix r = m;
    for (size_t c = 0; c < 3; ++c) {
        size_t k = 4 * c;
        float l = std::sqrt(m[k] * m[k] + m[k + 1] * m[k + 1] + m[k + 2] * m[k + 2]);
        p.s[c] = l;
        if (!(l > 1e-12f)) return p;
        for (size_t i = 0; i < 3; ++i) r[k + i] /= l;
    }
    float tr = r[0] + r[5] + r[10];
    if (tr > 0) { float s = 2 * std::sqrt(1 + tr); p.r = {(r[6] - r[9]) / s, (r[8] - r[2]) / s, (r[1] - r[4]) / s, s / 4}; }
    else {
        size_t i = r[5] > r[0] ? 1 : 0;
        if (r[10] > r[5 * i]) i = 2;
        size_t j = (i + 1) % 3, k = (i + 2) % 3;
        float s = 2 * std::sqrt(std::max(1e-12f, 1 + r[5 * i] - r[5 * j] - r[5 * k]));
        p.r[i] = s / 4; p.r[j] = (r[4 * i + j] + r[4 * j + i]) / s; p.r[k] = (r[4 * i + k] + r[4 * k + i]) / s; p.r[3] = (r[4 * j + k] - r[4 * k + j]) / s;
    }
    p.r = normalized(p.r);
    return p;
}

void num(std::string& o, float v) {
    if (!std::isfinite(v)) v = 0;
    char b[32];
    o.append(b, size_t(snprintf(b, sizeof b, "%.9g", v)));
}
template <size_t N> std::string nums(const std::array<float, N>& a) {
    std::string o = "[";
    for (size_t i = 0; i < N; ++i) { if (i) o += ','; num(o, a[i]); }
    return o + ']';
}
template <typename T> std::string ints(const std::vector<T>& a) {
    std::string o = "[";
    for (size_t i = 0; i < a.size(); ++i) { if (i) o += ','; o += std::to_string(a[i]); }
    return o + ']';
}
std::string join(const std::vector<std::string>& v) {
    size_t n = 2;
    for (auto& s : v) n += s.size() + 1;
    std::string o;
    o.reserve(n);
    o = "[";
    for (size_t i = 0; i < v.size(); ++i) { if (i) o += ','; o += v[i]; }
    return o + ']';
}

struct Writer {
    Buffer bin;
    std::vector<std::string> views, accessors, materials, images, samplers, textures, nodes, meshes, skins, animations;
    std::vector<int> roots;
    bool unlit = false;

    size_t view(const void* d, size_t n, unsigned target = 0) {
        while (bin.size() % 4) bin.push_back(0);
        if (bin.size() + n > 0xf0000000ull) throw Bad("the model is too big for one .glb file");
        size_t at = bin.size();
        auto* p = static_cast<const uint8_t*>(d);
        bin.insert(bin.end(), p, p + n);
        std::string s = "{\"buffer\":0,\"byteOffset\":" + std::to_string(at) + ",\"byteLength\":" + std::to_string(n);
        if (target) s += ",\"target\":" + std::to_string(target);
        views.push_back(s + '}');
        return views.size() - 1;
    }
    size_t accessor(size_t v, unsigned comp, size_t count, const char* type, const std::string& more = {}) {
        accessors.push_back("{\"bufferView\":" + std::to_string(v) + ",\"componentType\":" + std::to_string(comp) + ",\"count\":" + std::to_string(count) + ",\"type\":\"" + type + "\"" + more + "}");
        return accessors.size() - 1;
    }
    template <typename T> size_t put(const std::vector<T>& d, unsigned comp, const char* type, unsigned target = 0, const std::string& more = {}) {
        return accessor(view(d.data(), d.size() * sizeof(T), target), comp, d.size(), type, more);
    }
    static std::string bounds(const std::vector<Vec3>& p) {
        Vec3 lo = p[0], hi = p[0];
        for (auto& v : p) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], v[k]); hi[k] = std::max(hi[k], v[k]); }
        return ",\"min\":" + nums(lo) + ",\"max\":" + nums(hi);
    }
    Buffer finish(const std::string& extras) {
        std::string j = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Asset Explorer (Riders Rebuilt)\"}";
        if (unlit) j += ",\"extensionsUsed\":[\"KHR_materials_unlit\"]";
        j += ",\"scene\":0,\"scenes\":[{\"nodes\":" + ints(roots) + "}],\"nodes\":" + join(nodes) + ",\"meshes\":" + join(meshes);
        if (!materials.empty()) j += ",\"materials\":" + join(materials);
        if (!skins.empty()) j += ",\"skins\":" + join(skins);
        if (!animations.empty()) j += ",\"animations\":" + join(animations);
        if (!images.empty()) j += ",\"images\":" + join(images) + ",\"samplers\":" + join(samplers) + ",\"textures\":" + join(textures);
        if (!extras.empty()) j += ",\"extras\":" + extras;
        while (bin.size() % 4) bin.push_back(0);
        j += ",\"bufferViews\":" + join(views) + ",\"accessors\":" + join(accessors) + ",\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}]}";
        while (j.size() % 4) j += ' ';
        uint64_t total = 28 + j.size() + bin.size();
        if (total > 0xffffffffull) throw Bad("the model is too big for one .glb file");
        Buffer o;
        o.reserve(size_t(total));
        auto le = [&](uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> 8 * i)); };
        le(0x46546c67); le(2); le(uint32_t(total)); le(uint32_t(j.size())); le(0x4e4f534a);
        o.insert(o.end(), j.begin(), j.end());
        le(uint32_t(bin.size())); le(0x004e4942);
        o.insert(o.end(), bin.begin(), bin.end());
        return o;
    }
};

float to_linear(float c) { return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f); }

struct EntryWriter {
    Writer& w;
    Scene::Entry& e;
    std::vector<std::string>& notes;
    std::vector<int> picture_index;  // image of each texture
    std::map<std::pair<int, unsigned>, int> texture_index;  // image + how it repeats
    std::vector<int> material_index;  // [material * 8 + variant]
    std::vector<Matrix> local;
    std::vector<size_t> shape_used;   // shapes that move at least one point

    // flag bits: 1 / 2 stop at the edge, 4 / 8 repeat, 10 / 20 mirror (across / down)
    int picture(int t, uint32_t flags) {
        if (t < 0 || size_t(t) >= e.pictures.size() || e.pictures[size_t(t)].rgba.empty()) return -1;
        int& i = picture_index[size_t(t)];
        if (i < 0) {
            Buffer p = png(e.pictures[size_t(t)]);
            size_t v = w.view(p.data(), p.size());
            std::string name = size_t(t) < e.picture_names.size() ? e.picture_names[size_t(t)] : "";
            w.images.push_back("{\"name\":" + json_text(clean_name(name)) + ",\"bufferView\":" + std::to_string(v) + ",\"mimeType\":\"image/png\"}");
            i = int(w.images.size() - 1);
        }
        unsigned wrap = flags >> 16 & 0x3f;
        int& x = texture_index.try_emplace({i, wrap}, -1).first->second;
        if (x >= 0) return x;
        std::string sm = fmt("{\"magFilter\":9729,\"minFilter\":9987,\"wrapS\":%d,\"wrapT\":%d}", wrap & 0x10 ? 33648 : wrap & 1 ? 33071 : 10497, wrap & 0x20 ? 33648 : wrap & 2 ? 33071 : 10497);
        size_t k = size_t(std::find(w.samplers.begin(), w.samplers.end(), sm) - w.samplers.begin());
        if (k == w.samplers.size()) w.samplers.push_back(sm);
        w.textures.push_back("{\"sampler\":" + std::to_string(k) + ",\"source\":" + std::to_string(i) + "}");
        return x = int(w.textures.size() - 1);
    }

    int material(const Mesh& x) {
        unsigned variant = (x.blend == 2 ? 1u : x.blend == 4 ? 2u : 0u) + (x.has_normal ? 0u : 4u);
        int& slot = material_index[size_t(x.material) * 8 + variant];
        if (slot >= 0) return slot;
        const Material& m = e.model.materials[size_t(x.material)];
        int base = -1, layers = 0;
        std::string stages;
        for (auto& s : m.stages) {
            int p = x.has_uv || x.has_uv2 ? picture(s.texture, s.flags) : -1;
            // the first layer is the picture on the surface; reflections and shine maps have other flags
            if (base < 0 && p >= 0 && (s.flags & 0xff) == 1) base = p;
            stages += fmt("%s{\"flags\":\"0x%08X\",\"texture\":%d}", layers++ ? "," : "", s.flags, p);
        }
        if (base < 0 && !m.stages.empty() && x.has_uv) base = picture(m.stages[0].texture, m.stages[0].flags);
        // the game lights surfaces at about 0.75 grey; scale so that reads as white and colours keep their hue
        float top = std::max({m.diffuse[0], m.diffuse[1], m.diffuse[2], .75f});
        std::array<float, 4> f{1, 1, 1, m.alpha};
        if (!x.has_colour && !(x.has_normal == false && base >= 0)) for (size_t k = 0; k < 3; ++k) f[k] = m.diffuse[k] / top;
        const char* alpha = variant & 1 ? "BLEND" : variant & 2 ? "MASK" : m.alpha < 1 ? "BLEND" : "OPAQUE";
        bool additive = (variant & 1) && m.dst == 1;
        std::string o = fmt("{\"name\":\"Material %d%s\",\"doubleSided\":true,\"alphaMode\":\"%s\",\"pbrMetallicRoughness\":{\"metallicFactor\":0,\"roughnessFactor\":0.9", x.material, additive ? " (glow)" : "", alpha);
        if (f != std::array<float, 4>{1, 1, 1, 1}) o += ",\"baseColorFactor\":" + nums(f);
        if (base >= 0) o += ",\"baseColorTexture\":{\"index\":" + std::to_string(base) + "}";
        o += "}";
        if (!x.has_normal) { o += ",\"extensions\":{\"KHR_materials_unlit\":{}}"; w.unlit = true; }
        o += ",\"extras\":{\"riders\":{\"ambient\":" + nums(m.ambient) + ",\"diffuse\":" + nums(m.diffuse) + ",\"specular\":" + nums(m.specular) +
             fmt(",\"power\":%.6g,\"flags\":\"0x%08X\",\"additive\":%s,\"layers\":[", m.power, m.flags, additive ? "true" : "false") + stages + "]}}}";
        w.materials.push_back(o);
        return slot = int(w.materials.size() - 1);
    }

    std::string primitive(const Mesh& x, bool skin, bool can_hide) {
        std::vector<Vec3> pos, nrm;
        std::vector<std::array<float, 2>> uv, uv2;
        std::vector<std::array<uint16_t, 4>> joints, col;
        std::vector<std::array<float, 4>> weights;
        for (const Vertex& v : x.vertices) {
            const Vec3 &p = v.position, &n = v.normal;
            pos.push_back(p);
            if (x.has_normal) nrm.push_back(n);
            if (x.has_uv) uv.push_back(v.uv);
            if (x.has_uv2) uv2.push_back(v.uv2);
            if (x.has_colour) {
                std::array<uint16_t, 4> c;
                for (size_t k = 0; k < 4; ++k) c[k] = uint16_t(std::lround((k < 3 ? to_linear(v.colour[k] / 255.f) : v.colour[k] / 255.f) * 65535));
                col.push_back(c);
            }
            if (skin) { joints.push_back(v.joints); weights.push_back(v.weights); }
        }
        auto S = [](size_t v) { return std::to_string(v); };
        std::string o = "{\"attributes\":{\"POSITION\":" + S(w.put(pos, 5126, "VEC3", 34962, Writer::bounds(pos)));
        if (!nrm.empty()) o += ",\"NORMAL\":" + S(w.put(nrm, 5126, "VEC3", 34962));
        if (!uv.empty()) o += ",\"TEXCOORD_0\":" + S(w.put(uv, 5126, "VEC2", 34962));
        if (!uv2.empty()) o += (uv.empty() ? ",\"TEXCOORD_0\":" : ",\"TEXCOORD_1\":") + S(w.put(uv2, 5126, "VEC2", 34962));
        if (!col.empty()) o += ",\"COLOR_0\":" + S(w.put(col, 5123, "VEC4", 34962, ",\"normalized\":true"));
        if (skin) o += ",\"JOINTS_0\":" + S(w.put(joints, 5123, "VEC4", 34962)) + ",\"WEIGHTS_0\":" + S(w.put(weights, 5126, "VEC4", 34962));
        o += "},\"indices\":" + S(w.put(x.indices, 5125, "SCALAR", 34963)) + ",\"material\":" + S(size_t(material(x)));
        if (!shape_used.empty() || can_hide) {
            // face shapes: glTF wants every primitive to list the same shapes; unmoved ones share one empty accessor
            std::string targets;
            size_t empty = size_t(-1);
            for (size_t si : shape_used) {
                const auto& pts = e.model.shapes[si].positions[size_t(x.list)];
                std::vector<uint32_t> idx;
                std::vector<Vec3> d;
                Vec3 lo{}, hi{};
                for (size_t i = 0; i < x.vertices.size() && !pts.empty(); ++i) {
                    const Vec3 &a = x.vertices[i].position, &b = pts[x.vertices[i].source];
                    Vec3 q{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
                    if (std::abs(q[0]) + std::abs(q[1]) + std::abs(q[2]) < 1e-7f) continue;
                    idx.push_back(uint32_t(i)); d.push_back(q);
                    for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], q[k]); hi[k] = std::max(hi[k], q[k]); }
                }
                size_t a;
                if (idx.size() == x.vertices.size()) {  // every point moves: 0 is not part of the range
                    lo = hi = d[0];
                    for (auto& q : d) for (size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], q[k]); hi[k] = std::max(hi[k], q[k]); }
                }
                std::string head = "{\"componentType\":5126,\"count\":" + S(x.vertices.size()) + ",\"type\":\"VEC3\",\"min\":" + nums(lo) + ",\"max\":" + nums(hi);
                if (idx.empty()) {
                    if (empty == size_t(-1)) { w.accessors.push_back(head + "}"); empty = w.accessors.size() - 1; }
                    a = empty;
                } else {
                    size_t iv = w.view(idx.data(), idx.size() * 4), dv = w.view(d.data(), d.size() * sizeof(Vec3));
                    w.accessors.push_back(head + ",\"sparse\":{\"count\":" + S(idx.size()) + ",\"indices\":{\"bufferView\":" + S(iv) + ",\"componentType\":5125},\"values\":{\"bufferView\":" + S(dv) + "}}}");
                    a = w.accessors.size() - 1;
                }
                targets += (targets.empty() ? "" : ",") + std::string("{\"POSITION\":") + S(a) + "}";
            }
            if (can_hide) {  // glTF can't switch a part off, so a last shape folds it into one point
                std::vector<Vec3> d;
                for (auto& v : x.vertices) d.push_back({-v.position[0], -v.position[1], -v.position[2]});
                targets += (targets.empty() ? "" : ",") + std::string("{\"POSITION\":") + S(w.put(d, 5126, "VEC3", 34962, Writer::bounds(d))) + "}";
            }
            o += ",\"targets\":[" + targets + "]";
        }
        return o + "}";
    }

    std::string mesh_json(const std::string& name, const std::vector<std::string>& prims, int hidden = -1) {
        std::string o = "{\"name\":" + json_text(name) + ",\"primitives\":" + join(prims);
        if (!shape_used.empty() || hidden >= 0) {
            std::string z, n;
            for (size_t i = 0; i < shape_used.size(); ++i) { z += i ? ",0" : "0"; n += fmt("%s\"Shape %zu\"", i ? "," : "", shape_used[i]); }
            if (hidden >= 0) { z += std::string(z.empty() ? "" : ",") + (hidden ? "1" : "0"); n += std::string(n.empty() ? "" : ",") + "\"Hidden\""; }
            o += ",\"weights\":[" + z + "],\"extras\":{\"targetNames\":[" + n + "]}";
        }
        return o + "}";
    }

    struct ShapeNode { int node, part; bool hidden; };  // part: the switchable bone, or -1
    static bool hidden_at(const Motion& m, int part, float frame, bool usual) {
        for (auto& t : m.tracks) if ((t.flags & 0x100000u) && int(t.id) == part && !t.keys.empty()) return t.at(frame)[0] > .5f;
        return usual;
    }

    void clip(const Motion& m, const Motion* shapes, size_t first_node, const std::vector<ShapeNode>& shape_nodes) {
        const Model& model = e.model;
        std::vector<std::string> samplers, channels;
        unsigned frames = unsigned(std::ceil(m.last - m.first));
        std::vector<float> times;
        for (unsigned i = 0; i <= frames; ++i) times.push_back(std::min(float(i), m.last - m.first) / m.rate);
        size_t input = size_t(-1), still = size_t(-1);
        auto time = [&](bool constant) {
            size_t& a = constant ? still : input;
            if (a == size_t(-1)) {
                std::vector<float> t = constant ? std::vector<float>{0.f} : times;
                a = w.put(t, 5126, "SCALAR", 0, ",\"min\":[0],\"max\":[" + fmt("%.9g", t.back()) + "]");
            }
            return std::to_string(a);
        };
        auto emit = [&](size_t node, const char* path, auto values, const char* type) {
            bool constant = true;
            for (auto& v : values) for (size_t k = 0; k < v.size(); ++k) if (std::abs(v[k] - values[0][k]) > 1e-6f) constant = false;
            if (constant) values.resize(1);
            size_t a = w.put(values, 5126, type);
            channels.push_back("{\"sampler\":" + std::to_string(samplers.size()) + ",\"target\":{\"node\":" + std::to_string(node) + ",\"path\":\"" + path + "\"}}");
            samplers.push_back("{\"input\":" + time(constant) + ",\"output\":" + std::to_string(a) + "}");
        };
        std::vector<std::vector<const Track*>> by(model.bones.size());
        for (auto& t : m.tracks) if (t.mask && !t.keys.empty() && t.id < by.size()) by[t.id].push_back(&t);
        for (size_t j = 0; j < by.size(); ++j) {
            if (by[j].empty()) continue;
            unsigned mask = 0;
            for (auto* t : by[j]) mask |= t->mask;
            Pose rest = pose_of(local[j]);
            Vec3 angles0 = model.bones[j].euler;
            // the order the three angles are applied in: the bone says so (100: x z y, 200: z x y); another one is only
            // taken when that clearly doesn't give the rest pose
            uint32_t bf = model.bones[j].flags & 0x300;
            std::array<int, 3> order = bf == 0x100 ? std::array<int, 3>{0, 2, 1} : bf == 0x200 ? std::array<int, 3>{2, 0, 1} : std::array<int, 3>{0, 1, 2}, trial{0, 1, 2};
            float score = std::abs(dot(rest.r, euler(angles0, order))) + 1e-3f;
            do {
                float q = std::abs(dot(rest.r, euler(angles0, trial)));
                if (q > score + 1e-5f) { score = q; order = trial; }
            } while (std::next_permutation(trial.begin(), trial.end()));
            Quat b = euler(angles0, order), fix = qmul(rest.r, {-b[0], -b[1], -b[2], b[3]});
            std::vector<Vec3> ts, ss;
            std::vector<Quat> rs;
            for (float sec : times) {
                float frame = m.first + sec * m.rate;
                Vec3 t = rest.t, s = rest.s, a = angles0;
                Quat r{};
                bool quat = false;
                for (auto* k : by[j]) {
                    Quat v = k->at(frame);
                    if (k->mask == 0x4000) { r = normalized(v); quat = true; continue; }
                    size_t c = 0;
                    for (size_t x = 0; x < 3; ++x) if (k->mask & (0x100u << x)) t[x] = v[c++];
                    for (size_t x = 0; x < 3; ++x) if (k->mask & (0x800u << x)) a[x] = v[c++];
                    for (size_t x = 0; x < 3; ++x) if (k->mask & (0x8000u << x)) s[x] = v[c++];
                }
                if (!quat) r = normalized(qmul(fix, euler(a, order)));
                if (!rs.empty() && dot(rs.back(), r) < 0) for (auto& x : r) x = -x;
                ts.push_back(t); rs.push_back(r); ss.push_back(s);
            }
            if (mask & 0x700) emit(first_node + j, "translation", ts, "VEC3");
            if (mask & 0x7800) emit(first_node + j, "rotation", rs, "VEC4");
            if (mask & 0x38000) emit(first_node + j, "scale", ss, "VEC3");
        }
        std::vector<const Track*> tr(shape_used.size());
        if (shapes)
            for (auto& t : shapes->tracks)
                for (size_t i = 0; i < shape_used.size(); ++i) if (t.id == shape_used[i] && !t.keys.empty()) tr[i] = &t;
        for (auto& n : shape_nodes) {
            if (n.part < 0 && !shapes) continue;
            std::vector<float> out;
            bool switches = false, was = false, same = !shapes;
            for (size_t i = 0; i < times.size(); ++i) {
                if (shapes) for (auto* t : tr) out.push_back(t ? t->at(shapes->first + times[i] * m.rate)[0] : 0.f);
                else out.insert(out.end(), shape_used.size(), 0.f);
                if (n.part < 0) continue;
                bool h = hidden_at(m, n.part, m.first + times[i] * m.rate, n.hidden);
                switches |= i && h != was;
                was = h;
                out.push_back(h ? 1.f : 0.f);
            }
            same &= !switches;
            if (same) out.resize(out.size() / times.size());
            size_t a = w.put(out, 5126, "SCALAR");
            channels.push_back("{\"sampler\":" + std::to_string(samplers.size()) + ",\"target\":{\"node\":" + std::to_string(n.node) + ",\"path\":\"weights\"}}");
            samplers.push_back("{\"input\":" + time(same) + ",\"output\":" + std::to_string(a) + (switches ? ",\"interpolation\":\"STEP\"" : "") + "}");
        }
        if (m.stray) notes.push_back(fmt("%s: %u animation keys were out of order and left out", m.name.c_str(), m.stray));
        if (channels.empty()) { notes.push_back("animation " + m.name + " moves nothing"); return; }
        w.animations.push_back("{\"name\":" + json_text(m.name) + ",\"channels\":" + join(channels) + ",\"samplers\":" + join(samplers) + "}");
    }

    size_t write(size_t number, bool clips) {
        Model& m = e.model;
        picture_index.assign(e.pictures.size(), -1);
        material_index.assign(m.materials.size() * 8, -1);
        for (size_t i = 0; i < m.bones.size(); ++i) {
            Matrix world = inverse(m.bones[i].inverse_bind);
            int p = m.bones[i].parent;
            local.push_back(p < 0 ? world : multiply(m.bones[size_t(p)].inverse_bind, world));
        }
        for (size_t i = 0; i < m.shapes.size(); ++i) {
            bool any = false;
            for (auto& x : m.meshes) {
                const auto& pts = m.shapes[i].positions[size_t(x.list)];
                if (pts.empty()) continue;
                for (auto& v : x.vertices) {
                    const Vec3 &a = v.position, &b = pts[v.source];
                    if (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) >= 1e-7f) { any = true; break; }
                }
                if (any) break;
            }
            if (any) shape_used.push_back(i);
        }
        bool weighted = false;
        size_t triangles = 0;
        for (auto& x : m.meshes) { weighted |= x.weighted && !x.indices.empty(); triangles += x.indices.size() / 3; }
        if (!triangles) return 0;
        std::string name = m.name.empty() ? fmt("Model %zu", number) : m.name.substr(0, m.name.rfind('.'));
        bool skin = e.places.empty() && (weighted || (clips && !e.motions.empty()));
        if (!skin) {  // nothing bends or moves: plain objects, one per part, already in place
            std::vector<int> kids;
            size_t top = w.nodes.size();
            w.nodes.push_back("");
            for (size_t n = 0; n < m.bones.size(); ++n)
                for (int hidden = 0; hidden < 2; ++hidden) {
                    std::vector<std::string> prims;
                    for (auto& x : m.meshes) if (size_t(x.node) == n && x.hidden == bool(hidden) && !x.indices.empty()) prims.push_back(primitive(x, false, false));
                    if (prims.empty()) continue;
                    std::string label = name + fmt(" part %zu", n);
                    w.meshes.push_back(mesh_json(label, prims));
                    kids.push_back(int(w.nodes.size()));
                    w.nodes.push_back("{\"name\":" + json_text(label) + ",\"mesh\":" + std::to_string(w.meshes.size() - 1) + (hidden ? ",\"scale\":[0,0,0],\"extras\":{\"hidden_in_game\":true}" : "") + "}");
                }
            if (e.places.empty()) {
                w.nodes[top] = "{\"name\":" + json_text(name) + ",\"children\":" + ints(kids) + "}";
                w.roots.push_back(int(top));
                return triangles;
            }
            // the same object in many places: every copy is a node that uses the same mesh
            std::vector<std::string> parts(w.nodes.begin() + std::ptrdiff_t(top) + 1, w.nodes.end());
            for (size_t c = 0; c < e.places.size(); ++c) {
                if (c) {
                    top = w.nodes.size();
                    w.nodes.push_back("");
                    kids.clear();
                    for (auto& p : parts) { kids.push_back(int(w.nodes.size())); w.nodes.push_back(p); }
                }
                const auto& at = e.places[c];
                Vec3 r;
                for (size_t k = 0; k < 3; ++k) r[k] = at.turn[k] * 3.14159265f / 180;
                w.nodes[top] = "{\"name\":" + json_text(name + fmt(" %zu", c + 1)) + ",\"translation\":" + nums(at.at) + ",\"rotation\":" + nums(euler(r, {0, 1, 2})) + ",\"scale\":" + nums(at.size) + ",\"children\":" + ints(kids) + "}";
                w.roots.push_back(int(top));
            }
            return triangles * e.places.size();
        }
        // skeleton
        size_t first = w.nodes.size();
        std::vector<std::vector<int>> kids(m.bones.size());
        std::vector<int> joints, mine;
        std::vector<Matrix> binds;
        w.nodes.resize(first + m.bones.size());
        for (size_t i = 0; i < m.bones.size(); ++i) {
            int p = m.bones[i].parent;
            if (p < 0) mine.push_back(int(first + i)); else kids[size_t(p)].push_back(int(first + i));
            joints.push_back(int(first + i));
            // the joint matrix glTF rebuilds from translation / turn / scale, so the resting model is exact
            binds.push_back(m.bones[i].inverse_bind);
            for (size_t k : {3u, 7u, 11u}) binds.back()[k] = 0;
            binds.back()[15] = 1;
        }
        std::set<int> parts;  // bones whose pieces can be switched off
        for (auto& x : m.meshes) if (x.hidden) parts.insert(x.node);
        for (auto& mo : e.motions) for (auto& t : mo.tracks) if (clips && (t.flags & 0x100000u)) parts.insert(int(t.id));
        std::vector<ShapeNode> shape_nodes;
        std::vector<std::string> prims;
        for (auto& x : m.meshes) if (!parts.count(x.node) && !x.indices.empty()) prims.push_back(primitive(x, true, false));
        int skin_at = int(w.skins.size());
        w.skins.push_back("");
        for (int n : parts) {
            std::vector<std::string> alt;
            bool hidden = false;
            for (auto& x : m.meshes) if (x.node == n && !x.indices.empty()) { alt.push_back(primitive(x, true, true)); hidden = x.hidden; }
            if (alt.empty()) continue;
            if (clips && !e.motions.empty()) hidden = hidden_at(e.motions[0], n, e.motions[0].first, hidden);
            std::string label = name + fmt(" switchable part %d", n);
            w.meshes.push_back(mesh_json(label, alt, hidden));
            shape_nodes.push_back({int(w.nodes.size()), n, hidden});
            w.roots.push_back(int(w.nodes.size()));  // skinned meshes follow their joints, so they belong at the top
            w.nodes.push_back("{\"name\":" + json_text(label) + ",\"mesh\":" + std::to_string(w.meshes.size() - 1) + ",\"skin\":" + std::to_string(skin_at) + "}");
        }
        for (size_t i = 0; i < m.bones.size(); ++i) {
            Pose p = pose_of(local[i]);
            std::string o = "{\"name\":\"Joint " + std::to_string(i) + "\",\"translation\":" + nums(p.t) + ",\"rotation\":" + nums(p.r) + ",\"scale\":" + nums(p.s);
            if (!kids[i].empty()) o += ",\"children\":" + ints(kids[i]);
            w.nodes[first + i] = o + "}";
        }
        if (!prims.empty()) {
            w.meshes.push_back(mesh_json(name, prims));
            w.roots.push_back(int(w.nodes.size()));
            if (!shape_used.empty()) shape_nodes.push_back({int(w.nodes.size()), -1, false});
            w.nodes.push_back("{\"name\":" + json_text(name + " mesh") + ",\"mesh\":" + std::to_string(w.meshes.size() - 1) + ",\"skin\":" + std::to_string(skin_at) + "}");
        }
        w.skins[size_t(skin_at)] = "{\"joints\":" + ints(joints) + ",\"inverseBindMatrices\":" + std::to_string(w.put(binds, 5126, "MAT4")) + "}";
        w.roots.push_back(int(w.nodes.size()));
        w.nodes.push_back("{\"name\":" + json_text(name) + ",\"children\":" + ints(mine) + "}");
        if (clips)
            for (auto& mo : e.motions) {
                const Motion* face = nullptr;
                for (auto& s : e.shape_motions) if (s.name == mo.name) face = &s;
                clip(mo, face, first, shape_nodes);
            }
        return triangles;
    }
};
}  // namespace

Pose world_pose(const Model& m, size_t b) { return pose_of(inverse(m.bones.at(b).inverse_bind)); }
Pose rest_pose(const Model& m, size_t b) {
    Matrix w = inverse(m.bones.at(b).inverse_bind);
    int p = m.bones[b].parent;
    return pose_of(p < 0 ? w : multiply(m.bones[size_t(p)].inverse_bind, w));
}

Buffer Scene::glb(bool with_clips) {
    Writer w;
    size_t i = 0;
    for (auto& e : entries) triangles += EntryWriter{w, e, notes, {}, {}, {}, {}, {}}.write(i++, with_clips);
    if (!triangles) throw Bad("the model has no surfaces to show");
    return w.finish("");
}

Buffer triangles_glb(const std::vector<std::pair<std::string, std::vector<Vec3>>>& groups) {
    Writer w;
    static const float shades[6][3]{{.75f, .75f, .78f}, {.9f, .55f, .35f}, {.4f, .65f, .9f}, {.5f, .8f, .5f}, {.85f, .8f, .4f}, {.75f, .5f, .85f}};
    size_t i = 0;
    for (auto& [name, pts] : groups) {
        if (pts.size() < 3) continue;
        auto& c = shades[i % 6];
        w.materials.push_back("{\"name\":" + json_text(name) + ",\"doubleSided\":true,\"pbrMetallicRoughness\":{\"metallicFactor\":0,\"roughnessFactor\":0.9,\"baseColorFactor\":" + nums(std::array<float, 4>{c[0], c[1], c[2], 1}) + "}}");
        w.meshes.push_back("{\"name\":" + json_text(name) + ",\"primitives\":[{\"attributes\":{\"POSITION\":" + std::to_string(w.put(pts, 5126, "VEC3", 34962, Writer::bounds(pts))) + "},\"material\":" + std::to_string(i) + "}]}");
        w.roots.push_back(int(i));
        w.nodes.push_back("{\"name\":" + json_text(name) + ",\"mesh\":" + std::to_string(i) + "}");
        ++i;
    }
    if (!i) throw Bad("no surfaces");
    return w.finish("");
}
}
