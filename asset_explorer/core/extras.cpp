#include "extras.h"

#include <algorithm>
#include <cmath>

namespace ex {
namespace {
float f(View v, size_t o) {
    float x = std::bit_cast<float>(v.le32(o));
    if (!std::isfinite(x)) throw Bad("a number in the file is damaged");
    return x;
}
Quat mul(Quat a, Quat b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
Quat conj(Quat q) { return {-q[0], -q[1], -q[2], q[3]}; }
Quat unit(Quat q) { float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); if (!(l > 1e-6f)) return {0, 0, 0, 1}; for (auto& x : q) x /= l; return q; }
Vec3 turn(Quat q, Vec3 v) { Quat r = mul(mul(q, {v[0], v[1], v[2], 0}), conj(q)); return {r[0], r[1], r[2]}; }
Quat from_to(Vec3 a, Vec3 b) {
    auto n = [](Vec3& v) { float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l > 1e-9f) for (auto& x : v) x /= l; };
    n(a); n(b);
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    if (d < -.9999f) { Vec3 o = std::abs(a[0]) < .9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0}; Vec3 c{a[1] * o[2] - a[2] * o[1], a[2] * o[0] - a[0] * o[2], a[0] * o[1] - a[1] * o[0]}; return unit({c[0], c[1], c[2], 0}); }
    return unit({a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0], 1 + d});
}
Track track(unsigned joint, bool turns) { Track t; t.id = joint; t.interpolation = 2; t.mask = turns ? 0x4000 : 0x700; t.axes = turns ? 4 : 3; return t; }

struct Body {  // a racer's skeleton at rest
    const Model& m;
    std::vector<Pose> local, world;
    explicit Body(const Model& x) : m(x) {
        if (m.bones.size() < 71) throw Bad("these moves are for another skeleton");
        for (size_t i = 0; i < m.bones.size(); ++i) { local.push_back(rest_pose(m, i)); world.push_back(world_pose(m, i)); }
    }
};
// one posed frame, parents first, as the game's own code builds it (rr_run.c drift_pose)
struct Rig {
    const Body& b;
    std::vector<Quat> q, w;
    explicit Rig(const Body& x) : b(x), q(x.m.bones.size()), w(x.m.bones.size()) { for (size_t i = 0; i < q.size(); ++i) keep(i); }
    Quat up(size_t i) const { int p = b.m.bones[i].parent; return p < 0 ? Quat{0, 0, 0, 1} : w[size_t(p)]; }
    void keep(size_t i) { q[i] = b.local[i].r; w[i] = unit(mul(up(i), q[i])); }
    void set(size_t i, Quat world) { w[i] = unit(world); q[i] = unit(mul(conj(up(i)), w[i])); }
    void delta(size_t i, Quat d) { set(i, mul(d, b.world[i].r)); }
    void aim(size_t i, Vec3 dir) { keep(i); set(i, mul(from_to(turn(w[i], b.local[i + 1].t), dir), w[i])); }
};
Buffer pcm_wav(View v, size_t at, unsigned rate, size_t frames, unsigned channels) {
    if (rate < 4000 || rate > 96000 || !channels || channels > 2 || frames > 10000000) throw Bad("the sound is damaged");
    Sound s{rate, channels, {}, {}};
    View d = v.sub(at, frames * channels * 2);
    for (size_t i = 0; i + 1 < d.n; i += 2) s.pcm.push_back(int16_t(d.p[i] | d.p[i + 1] << 8));
    return wav(s);
}
}  // namespace

std::vector<Motion> run_clips(View v, const Model& racer, bool shadow) {
    static const char* const sonic_names[]{"Idle", "Walk", "Run", "Dash", "Ground Boost", "Boost Left", "Boost Right", "Boost Brake", "Aerial Boost", "Fall", "Jump", "Landing", "Speedwalk", "Jog"};
    static const char* const shadow_names[]{"Idle", "Dash", "Ground Boost", "Ground Boost Left", "Ground Boost Right", "Boost Brake", "Boost Brake Exit", "Fall", "Aerial Boost", "Run", "Dash Left", "Dash Right", "Modern Dash"};
    if (!v.is(0, "RSK2") && !v.is(0, "RSK1")) throw Bad("not a file of running moves");
    Body body(racer);
    const bool heights = v.is(0, "RSK2");
    unsigned nb = v.le32(8), nc = v.le32(12);
    if (!nb || nb > 71 || nc > 64) throw Bad("the running moves are damaged");
    View bones = v.sub(16, nb);
    size_t p = 16 + nb;
    std::vector<Motion> out;
    for (unsigned c = 0; c < nc; ++c) {
        unsigned n = v.le32(p);
        float fps = f(v, p + 4);
        p += 8;
        if (!n) continue;
        if (n > 1200 || !(fps >= 1 && fps <= 240)) throw Bad("the running moves are damaged");
        Motion m;
        const auto names = shadow ? std::pair(shadow_names, 13u) : std::pair(sonic_names, 14u);
        m.name = c < names.second ? names.first[c] : fmt("Move %u", c);
        m.last = float(n - 1); m.rate = fps;
        for (unsigned b = 0; b < nb; ++b) {
            if (bones.p[b] >= racer.bones.size()) throw Bad("these moves are for another skeleton");
            Track t = track(bones.p[b], true);
            for (unsigned i = 0; i < n; ++i) { size_t q = p + 16 * (size_t(i) * nb + b); t.keys.push_back({float(i), {f(v, q), f(v, q + 4), f(v, q + 8), f(v, q + 12)}}); }
            m.tracks.push_back(std::move(t));
        }
        p += size_t(n) * nb * 16;
        if (heights) {
            Track t = track(3, false);
            Vec3 r = body.local[3].t;
            for (unsigned i = 0; i < n; ++i) t.keys.push_back({float(i), {r[0], r[1] + f(v, p + 4 * size_t(i)), r[2], 0}});
            m.tracks.push_back(std::move(t));
            p += size_t(n) * 4;
        }
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<Motion> drift_clips(View v, const Model& racer) {
    static const char* const names[]{"Drift left start", "Drift left", "Drift left end", "Drift right start", "Drift right", "Drift right end"};
    if (!v.is(0, "RDR1") || v.le32(4) != 6 || v.le32(8) != 65) throw Bad("not a file of drift moves");
    Body body(racer);
    std::vector<Motion> out;
    size_t p = 12;
    const float hip = body.world[4].t[1];
    for (auto* name : names) {
        unsigned n = v.le32(p);
        Motion m;
        m.name = name; m.rate = f(v, p + 4); m.last = float(n) - 1;
        p += 8;
        if (!n || n > 4096 || !(m.rate > 1 && m.rate < 240)) throw Bad("the drift moves are damaged");
        Track root = track(3, false);
        std::vector<Track> tr;
        for (unsigned i = 0; i < racer.bones.size(); ++i) tr.push_back(track(i, true));
        for (unsigned i = 0; i < n; ++i, p += 260) {
            float r[65];
            for (size_t k = 0; k < 65; ++k) r[k] = f(v, p + 4 * k);
            auto D = [&](int k) { return unit({r[3 + k], r[4 + k], r[5 + k], r[6 + k]}); };
            auto V = [&](int k) { return Vec3{r[35 + k], r[36 + k], r[37 + k]}; };
            Rig g(body);
            g.set(3, {0, 0, 0, 1});
            g.delta(4, D(0));
            for (size_t k = 5; k < 71; ++k) g.keep(k);
            g.delta(6, D(4)); g.delta(7, D(8)); g.delta(8, D(8)); g.delta(9, D(12));
            for (size_t k = 10; k < 71; ++k) g.keep(k);  // everything below follows, then the limbs are placed
            for (size_t c : {30u, 40u}) {
                bool left = body.world[c + 1].t[0] > 0;
                g.delta(c, D(left ? 16 : 24));
                g.aim(c + 1, V(left ? 0 : 6)); g.aim(c + 2, V(left ? 3 : 9));
                g.delta(c + 3, D(left ? 20 : 28));
                for (size_t k = c + 4; k <= c + 9; ++k) g.keep(k);
            }
            for (size_t h : {60u, 65u}) {
                bool left = body.world[h].t[0] > 0;
                int a = left ? 12 : 21;
                g.aim(h, V(a)); g.aim(h + 1, V(a + 3)); g.aim(h + 2, V(a + 6));
                g.keep(h + 3); g.keep(h + 4);
            }
            Vec3 pel = body.local[4].t;
            root.keys.push_back({float(i), {r[0] * hip - pel[0], r[1] * hip - pel[1], r[2] * hip - pel[2], 0}});
            for (size_t k = 3; k < tr.size(); ++k) tr[k].keys.push_back({float(i), g.q[k]});
        }
        m.tracks.push_back(std::move(root));
        for (size_t k = 3; k < tr.size(); ++k) m.tracks.push_back(std::move(tr[k]));
        out.push_back(std::move(m));
    }
    return out;
}

Motion card_pose(View v, const Model& racer) {
    if (!v.is(0, "RSC1")) throw Bad("not a stance");
    size_t n = v.le32(4);
    if (n != racer.bones.size() || n > 256) throw Bad("this stance is for another skeleton");
    Body body(racer);
    Motion m;
    m.name = "Stance on the select card"; m.last = 1; m.rate = 60;
    std::vector<Quat> w(n);
    std::vector<Vec3> at(n);
    for (size_t i = 0; i < n; ++i) {
        size_t o = 16 + 28 * i;
        Quat d = unit({f(v, o), f(v, o + 4), f(v, o + 8), f(v, o + 12)});
        w[i] = unit(mul(d, body.world[i].r));
        int p = racer.bones[i].parent;
        Vec3 a = body.world[i].t;
        if (p >= 0) {
            size_t q = 16 + 28 * size_t(p);
            Quat dp = unit({f(v, q), f(v, q + 4), f(v, q + 8), f(v, q + 12)});
            Vec3 s = body.world[size_t(p)].t, r = turn(dp, {a[0] - s[0], a[1] - s[1], a[2] - s[2]});
            for (size_t k = 0; k < 3; ++k) a[k] = at[size_t(p)][k] + r[k];
        }
        for (size_t k = 0; k < 3; ++k) a[k] += f(v, o + 16 + 4 * k);
        at[i] = a;
        Quat lq = w[i];
        Vec3 lt = a;
        if (p >= 0) {
            Quat back = conj(w[size_t(p)]);
            const Vec3& b = at[size_t(p)];
            lq = unit(mul(back, w[i]));
            lt = turn(back, {a[0] - b[0], a[1] - b[1], a[2] - b[2]});
            for (size_t k = 0; k < 3; ++k) lt[k] /= std::max(1e-6f, body.world[size_t(p)].s[k]);
        }
        Track t = track(unsigned(i), true), s = track(unsigned(i), false);
        for (float fr : {0.f, 1.f}) { t.keys.push_back({fr, lq}); s.keys.push_back({fr, {lt[0], lt[1], lt[2], 0}}); }
        m.tracks.push_back(std::move(t)); m.tracks.push_back(std::move(s));
    }
    // which hand is shown: the others are hidden, as the game's own moves do it
    for (int side = 0; side < 2; ++side) {
        int hand = int(v.le32(8 + 4 * size_t(side)));
        unsigned from = hand >= 34 && hand <= 39 ? 34 : hand >= 44 && hand <= 49 ? 44 : 0;
        for (unsigned k = from; from && k < from + 6; ++k) { Track t; t.flags = 0x100000; t.id = k; t.interpolation = 4; t.axes = 1; t.keys.push_back({0, {int(k) == hand ? 0.f : 1.f}}); m.tracks.push_back(std::move(t)); }
    }
    return m;
}

std::vector<NamedFile> boost_effect(View v) {
    if (!v.is(0, "RFX1")) throw Bad("not a boost effect");
    unsigned nt = v.le32(4), nm = v.le32(8), nl = v.le32(12);
    if (nt > 64 || nm > 64 || nl > 256) throw Bad("the boost effect is damaged");
    std::vector<NamedFile> out;
    Scene s;
    std::vector<Picture> pics;
    size_t p = 16;
    for (unsigned i = 0; i < nt; ++i) {
        unsigned w = v.le32(p), h = v.le32(p + 4);
        if (!w || !h || w > 4096 || h > 4096) throw Bad("the boost effect is damaged");
        View d = v.sub(p + 8, size_t(w) * h * 4);
        pics.push_back({w, h, Buffer(d.p, d.p + d.n)});
        out.push_back({fmt("Boost picture %u.png", i + 1), png(pics.back())});
        p += 8 + d.n;
    }
    std::vector<size_t> at, count;
    for (unsigned i = 0; i < nm; ++i) { unsigned n = v.le32(p); if (n > 1000000) throw Bad("the boost effect is damaged"); at.push_back(p + 4); count.push_back(n); v.at(p + 4, size_t(n) * 24); p += 4 + size_t(n) * 24; }
    for (unsigned l = 0; l < nl; ++l) {  // every layer: a mesh with a picture (the first three numbers: group, mesh, picture)
        size_t mesh = size_t(f(v, p + 4)), pic = size_t(f(v, p + 8));
        p += 96 * 4;
        if (mesh >= nm || pic >= nt) throw Bad("the boost effect is damaged");
        Scene::Entry e;
        e.model.name = fmt("Boost layer %u", l + 1);
        Bone b{-1, {}, {}, 0};
        b.inverse_bind[0] = b.inverse_bind[5] = b.inverse_bind[10] = b.inverse_bind[15] = 1;
        e.model.bones.push_back(b);
        Material m;
        m.dst = 1;
        m.stages.push_back({0x000c0101, 0});
        e.model.materials.push_back(m);
        Mesh x;
        x.material = 0; x.blend = 2; x.has_uv = x.has_colour = true;
        for (size_t i = 0; i < count[mesh]; ++i) {
            size_t o = at[mesh] + 24 * i;
            Vertex q;
            q.position = {f(v, o), f(v, o + 4), f(v, o + 8)};
            q.uv = {f(v, o + 12), f(v, o + 16)};
            for (size_t k = 0; k < 4; ++k) q.colour[k] = v.u8(o + 20 + k);
            x.vertices.push_back(q);
        }
        for (uint32_t i = 0; i + 2 < x.vertices.size(); i += 3) for (uint32_t k = 0; k < 3; ++k) x.indices.push_back(i + k);
        e.model.list_sizes.push_back(x.vertices.size());
        e.model.meshes.push_back(std::move(x));
        e.pictures.push_back(pics[pic]);
        e.picture_names.push_back(fmt("Boost picture %zu", pic + 1));
        s.entries.push_back(std::move(e));
    }
    out.push_back({"Boost effect.glb", s.glb(false)});
    return out;
}

std::vector<NamedFile> boost_sounds(View v) {
    if (!v.is(0, "RBS1")) throw Bad("not a file of boost sounds");
    std::vector<NamedFile> out;
    for (size_t p = 4; p < v.n;) {
        unsigned rate = v.le32(p), frames = v.le32(p + 4), ch = v.le32(p + 16);
        out.push_back({fmt("Boost sound %zu.wav", out.size() + 1), pcm_wav(v, p + 20, rate, frames, ch)});
        p += 20 + size_t(frames) * ch * 2;
    }
    return out;
}

std::vector<NamedFile> jet_files(View v) {
    if (!v.is(0, "AJF1")) throw Bad("not a jet effect");
    std::vector<NamedFile> out;
    size_t p = 4 + 120 + 49 * 4;  // where the jets sit, then their directions, times and colours
    View d = v.sub(p, 256 * 512);
    Picture a{256, 512, {}};
    for (size_t i = 0; i < d.n; ++i) a.rgba.insert(a.rgba.end(), {255, 255, 255, d.p[i]});
    out.push_back({"Jet flame picture.png", png(a)});
    p += d.n;
    while (p < v.n) {
        unsigned rate = v.le32(p), n = v.le32(p + 4);
        out.push_back({fmt("Jet sound %zu.wav", out.size()), pcm_wav(v, p + 16, rate, n, 1)});
        p += 16 + size_t(n) * 2;
    }
    return out;
}

std::string jet_points(View v) {
    if (!v.is(0, "AJT1")) throw Bad("not a list of jets");
    std::string o = "shoe,jet,x,y,z\r\n";
    for (size_t i = 0; i < 10; ++i) o += fmt("%s,%zu,%.7g,%.7g,%.7g\r\n", i < 5 ? "first" : "second", i % 5 + 1, f(v, 4 + 12 * i), f(v, 8 + 12 * i), f(v, 12 + 12 * i));
    return o;
}
}
