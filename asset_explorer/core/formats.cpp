#include "formats.h"

#include <algorithm>
#include <cmath>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "../../runtime/src/third_party/stb_image_write.h"

namespace ex {
// ------------------------------------------------------------------ archives
bool is_packed(View f) { return f.n > 0x20 && (f.u32(0) & ~3u) == 0x80000000u && (f.u32(0) & 3u) == 1 && f.u32(4) < (256u << 20); }

Buffer unpack(View f) {
    size_t want = f.u32(4), i = 0x20;
    Buffer out;
    out.reserve(want);
    uint64_t acc = 0;
    unsigned nb = 0;
    while (out.size() < want) {
        while (nb < 17 && i < f.n) { acc = acc << 8 | f.p[i++]; nb += 8; }
        if (nb < 9) throw Bad("the packed file ends too early");
        if (acc >> (nb - 1) & 1) {
            if (nb < 17) throw Bad("the packed file ends too early");
            unsigned v = unsigned(acc >> (nb - 17)) & 0xffff, dist = v >> 8, len = v & 0xff;
            nb -= 17;
            if (!dist || dist > out.size()) throw Bad("the packed file is damaged");
            for (; len && out.size() < want; --len) out.push_back(out[out.size() - dist]);
        } else {
            out.push_back(uint8_t(acc >> (nb - 9)));
            nb -= 9;
        }
    }
    return out;
}

std::vector<Part> archive_parts(View f) {
    if (f.n < 16) return {};
    size_t g = f.u32(0);
    if (!g || g > 4096 || 4 + g > f.n) return {};
    size_t total = 0, index = (g + 7) & ~size_t(3), offs = index + 4 * g;
    for (size_t i = 0; i < g; ++i) total += f.u8(4 + i);
    if (!total || offs + 4 * total > f.n) return {};
    std::vector<size_t> starts;
    for (size_t i = 0; i < total; ++i) {
        size_t o = f.u32(offs + 4 * i);
        if (!o) continue;
        if (o < offs + 4 * total || o > f.n) return {};
        starts.push_back(o);
    }
    if (starts.empty()) return {};
    starts.push_back(f.n);
    std::sort(starts.begin(), starts.end());
    std::vector<Part> out;
    for (size_t i = 0; i < g; ++i) {
        unsigned first = f.u16(index + 2 * i), type = f.u16(index + 2 * (g + i));
        for (unsigned s = 0; s < f.u8(4 + i); ++s) {
            if (first + s >= total) return {};
            size_t o = f.u32(offs + 4 * (first + s)), end = o;
            if (o) { auto e = std::upper_bound(starts.begin(), starts.end(), o); if (e != starts.end()) end = *e; }
            out.push_back({unsigned(i), type, s, o, end - o});
        }
    }
    return out;
}

// ------------------------------------------------------------------ pictures
static size_t gvrt_at(View b, size_t o) {
    if (b.is(o, "GCIX") || b.is(o, "GBIX")) {
        if (o + 8 > b.n) return size_t(-1);
        uint32_t s = b.le32(o + 4);
        if (s > 64) return size_t(-1);
        o += 8 + s;
    }
    return b.is(o, "GVRT") && b.n - o >= 16 ? o : size_t(-1);
}

std::vector<TextureRef> texture_set(View b) {
    if (b.n < 32) return {};
    size_t count = b.u16(0);
    if (!count || 4 + 4 * count > b.n) return {};
    size_t names = 4 + 4 * count + (b.u16(2) ? count : 0), found = 0;
    std::vector<TextureRef> out;
    for (size_t i = 0; i < count; ++i) {
        size_t o = b.u32(4 + 4 * i);
        TextureRef t{b.text(names, 200), 0, 0, 0, 0, 0, 0};
        names += t.name.size() + 1;
        if (t.name.size() > 4 && (t.name.ends_with(".gvr") || t.name.ends_with(".GVR"))) t.name.resize(t.name.size() - 4);
        size_t g = o ? gvrt_at(b, o) : size_t(-1);
        if (g != size_t(-1)) {
            ++found;
            size_t len = b.le32(g + 4);  // counts the 8 bytes after it
            t.offset = g;
            t.size = std::min(len >= 8 ? len + 8 : 16, b.n - g);
            t.flags = b.u8(g + 10); t.format = b.u8(g + 11);
            t.w = b.u16(g + 12); t.h = b.u16(g + 14);
        }
        out.push_back(std::move(t));
    }
    if (!found) return {};
    return out;
}

static void rgb565(uint8_t* o, unsigned v) {
    o[0] = uint8_t((v >> 11 & 31) * 255 / 31); o[1] = uint8_t((v >> 5 & 63) * 255 / 63); o[2] = uint8_t((v & 31) * 255 / 31); o[3] = 255;
}
static void rgb5a3(uint8_t* o, unsigned v) {
    if (v & 0x8000) {
        o[0] = uint8_t((v >> 10 & 31) * 255 / 31); o[1] = uint8_t((v >> 5 & 31) * 255 / 31); o[2] = uint8_t((v & 31) * 255 / 31); o[3] = 255;
    } else {
        o[0] = uint8_t((v >> 8 & 15) * 17); o[1] = uint8_t((v >> 4 & 15) * 17); o[2] = uint8_t((v & 15) * 17); o[3] = uint8_t((v >> 12 & 7) * 255 / 7);
    }
}
static void colour16(uint8_t* o, unsigned v, unsigned kind) {  // 0 IA8, 1 RGB565, 2 RGB5A3
    if (kind == 1) rgb565(o, v);
    else if (kind == 2) rgb5a3(o, v);
    else { o[0] = o[1] = o[2] = uint8_t(v); o[3] = uint8_t(v >> 8); }
}
static void cmpr(uint8_t out[64], const uint8_t* s) {
    unsigned c0 = s[0] << 8 | s[1], c1 = s[2] << 8 | s[3];
    uint8_t p[4][4];
    rgb565(p[0], c0); rgb565(p[1], c1);
    for (int k = 0; k < 3; ++k) {
        p[2][k] = uint8_t(c0 > c1 ? (2 * p[0][k] + p[1][k]) / 3 : (p[0][k] + p[1][k]) / 2);
        p[3][k] = uint8_t(c0 > c1 ? (p[0][k] + 2 * p[1][k]) / 3 : p[2][k]);
    }
    p[2][3] = 255; p[3][3] = c0 > c1 ? 255 : 0;
    for (int i = 0; i < 16; ++i) std::memcpy(out + 4 * i, p[s[4 + i / 4] >> (6 - 2 * (i % 4)) & 3], 4);
}

const char* texture_format_name(unsigned f) {
    switch (f) {
    case 0: return "I4"; case 1: return "I8"; case 2: return "IA4"; case 3: return "IA8"; case 4: return "RGB565"; case 5: return "RGB5A3";
    case 6: return "RGBA8"; case 8: return "C4"; case 9: return "C8"; case 10: return "C14X2"; case 14: return "CMPR";
    default: return "unknown";
    }
}

Picture decode_gx(View d, unsigned f, unsigned flags, unsigned w, unsigned h) {
    if (!w || !h || w > 1024 || h > 1024) throw Bad("picture size not possible on a GameCube");
    unsigned bpp, bw = 8, bh = 8;  // block size
    switch (f) {
    case 0: bpp = 4; break;
    case 1: case 2: bpp = 8; bh = 4; break;
    case 3: case 4: case 5: case 10: bpp = 16; bw = bh = 4; break;
    case 6: bpp = 32; bw = bh = 4; break;
    case 8: bpp = 4; break;
    case 9: bpp = 8; bh = 4; break;
    case 14: bpp = 4; break;
    default: throw Bad(fmt("unknown texture format %u", f));
    }
    const uint8_t* pal = nullptr;
    unsigned pk = flags >> 4 & 3;
    size_t entries = 0;
    if (f == 8 || f == 9 || f == 10) {
        if (!(flags & 8)) throw Bad("its colour palette is stored elsewhere");
        entries = f == 8 ? 16 : f == 9 ? 256 : 16384;
        pal = d.at(0, entries * 2);
        d = d.from(entries * 2);
    }
    size_t bytes = size_t(bw) * bh * bpp / 8, bx = (w + bw - 1) / bw, by = (h + bh - 1) / bh;
    const uint8_t* s = d.at(0, bx * by * bytes);
    Picture out{w, h, Buffer(size_t(w) * h * 4)};
    uint8_t block[64 * 4];
    auto palette = [&](uint8_t* o, unsigned i) { colour16(o, pal[2 * i] << 8 | pal[2 * i + 1], pk); };
    for (size_t y = 0; y < by; ++y)
        for (size_t x = 0; x < bx; ++x, s += bytes) {
            for (unsigned i = 0; i < bw * bh; ++i) {
                uint8_t* o = block + 4 * i;
                unsigned v;
                switch (f) {
                case 0: v = (s[i / 2] >> (i & 1 ? 0 : 4) & 15) * 17; o[0] = o[1] = o[2] = o[3] = uint8_t(v); break;
                case 1: o[0] = o[1] = o[2] = o[3] = s[i]; break;
                case 2: o[0] = o[1] = o[2] = uint8_t((s[i] & 15) * 17); o[3] = uint8_t((s[i] >> 4) * 17); break;
                case 3: colour16(o, s[2 * i] << 8 | s[2 * i + 1], 0); break;
                case 4: colour16(o, s[2 * i] << 8 | s[2 * i + 1], 1); break;
                case 5: colour16(o, s[2 * i] << 8 | s[2 * i + 1], 2); break;
                case 6: o[3] = s[2 * i]; o[0] = s[2 * i + 1]; o[1] = s[32 + 2 * i]; o[2] = s[33 + 2 * i]; break;
                case 8: palette(o, s[i / 2] >> (i & 1 ? 0 : 4) & 15); break;
                case 9: palette(o, s[i]); break;
                case 10: palette(o, (s[2 * i] << 8 | s[2 * i + 1]) & 0x3fff); break;
                }
            }
            if (f == 14)
                for (int q = 0; q < 4; ++q) {
                    uint8_t t[64];
                    cmpr(t, s + 8 * q);
                    for (int r = 0; r < 4; ++r) std::memcpy(block + 4 * ((q / 2 * 4 + r) * 8 + q % 2 * 4), t + 16 * r, 16);
                }
            for (unsigned r = 0; r < bh && y * bh + r < h; ++r) {
                size_t px = x * bw, k = std::min<size_t>(bw, w - px);
                std::memcpy(&out.rgba[4 * ((y * bh + r) * w + px)], block + 4 * r * bw, 4 * k);
            }
        }
    return out;
}

Picture decode_texture(View g) {
    if (!g.is(0, "GVRT")) throw Bad("not a texture");
    return decode_gx(g.from(16), g.u8(11), g.u8(10), g.u16(12), g.u16(14));
}

Buffer png(const Picture& p) {
    Buffer out;
    auto put = [](void* c, void* d, int n) { auto* o = static_cast<Buffer*>(c); auto* q = static_cast<uint8_t*>(d); o->insert(o->end(), q, q + n); };
    if (!stbi_write_png_to_func(put, &out, int(p.w), int(p.h), 4, p.rgba.data(), int(4 * p.w))) throw Bad("the PNG could not be made");
    return out;
}

// ------------------------------------------------------------------ sound
Sound decode_adx(View d) {
    if (d.u8(0) != 0x80) throw Bad("not ADX sound");
    size_t start = d.u16(2) + 4u;
    unsigned enc = d.u8(4), bs = d.u8(5), bits = d.u8(6), ch = d.u8(7), rate = d.u32(8), total = d.u32(12), cutoff = d.u16(16);
    if (enc != 3 || bs != 18 || bits != 4 || !ch || ch > 8 || !rate || rate > 192000) throw Bad("a kind of ADX sound this app doesn't know");
    if (d.u8(19) & 8) throw Bad("encrypted ADX sound");
    const double a = std::sqrt(2.0) - std::cos(2 * 3.14159265358979323846 * cutoff / rate), b = std::sqrt(2.0) - 1;
    const double c = (a - std::sqrt((a + b) * (a - b))) / b;
    const int c1 = int(c * 2 * 4096), c2 = int(-(c * c) * 4096);
    constexpr unsigned per = 32;
    size_t frames = (size_t(total) + per - 1) / per, have = d.n > start ? (d.n - start) / (size_t(bs) * ch) : 0;
    Sound s{rate, ch, {}, {}};
    if (frames > have) { frames = have; total = unsigned(have * per); s.note = "the file ends early; everything that is there was converted"; }
    s.pcm.resize(size_t(total) * ch);
    std::vector<std::array<int, 2>> hist(ch);
    for (size_t f = 0; f < frames; ++f)
        for (unsigned k = 0; k < ch; ++k) {
            const uint8_t* p = d.p + start + (f * ch + k) * bs;
            int scale = ((p[0] << 8 | p[1]) & 0x1fff) + 1;
            auto& [h1, h2] = hist[k];
            for (unsigned i = 0; i < per; ++i) {
                int n = i & 1 ? p[2 + i / 2] & 15 : p[2 + i / 2] >> 4;
                if (n > 7) n -= 16;
                int v = std::clamp(n * scale + (c1 * h1 >> 12) + (c2 * h2 >> 12), -32768, 32767);
                size_t at = f * per + i;
                if (at < total) s.pcm[at * ch + k] = int16_t(v);
                h2 = h1; h1 = v;
            }
        }
    return s;
}

std::vector<Named> afs_files(View d) {
    if (!d.is(0, "AFS\0") || d.n < 16) return {};
    size_t n = d.le32(4);
    if (!n || n > 100000 || 8 + 8 * n + 8 > d.n) return {};
    size_t dir = d.le32(8 + 8 * n), dirn = d.le32(12 + 8 * n);
    if (!dir || dirn < 48 * n || dir > d.n || dirn > d.n - dir) dir = 0;
    std::vector<Named> out;
    for (size_t i = 0; i < n; ++i) {
        size_t o = d.le32(8 + 8 * i), s = d.le32(12 + 8 * i);
        std::string name = dir ? d.text(dir + 48 * i, 32) : std::string();
        out.push_back({name.empty() ? fmt("%04zu", i) : name, o, s});
    }
    return out;
}

std::vector<BankSample> bank_samples(View d) {
    if (!d.is(0, "gcaxDTPK")) return {};
    size_t at = d.u32(0xB8), pcm = 0;
    for (size_t i = 0x60; i + 8 <= d.n; i += 32) if (d.is(i, "gcaxPCMD")) { pcm = i; break; }
    if (at <= 0x60 || !pcm) return {};
    size_t n = size_t(d.u32(at)) + 1;
    std::vector<BankSample> out;
    for (size_t i = 0; i < n; ++i) {
        size_t r = at + 4 + 0x44 * i;
        if (r + 0x44 > pcm) break;
        BankSample s{pcm + d.u32(r), d.u32(r + 0x40), d.u16(r + 0x3C), d.u8(r + 0x3A) & 5u, {}};  // 0: DSP ADPCM, 4: 16-bit, 5: 8-bit samples
        for (int k = 0; k < 16; ++k) s.coef[size_t(k)] = d.s16(r + 12 + 2 * size_t(k));
        out.push_back(s);
    }
    return out;
}

Sound decode_dsp(View bank, const BankSample& b) {
    if (!b.rate) throw Bad("a kind of sample this app doesn't know");
    View d = bank.sub(b.offset, b.size);
    Sound s{b.rate, 1, {}, {}};
    if (b.kind == 4) { for (size_t p = 0; p + 1 < d.n; p += 2) s.pcm.push_back(d.s16(p)); return s; }
    if (b.kind == 5) { for (size_t p = 0; p < d.n; ++p) s.pcm.push_back(int16_t(int8_t(d.p[p]) * 256)); return s; }
    if (b.kind) throw Bad("a kind of sample this app doesn't know");
    int h1 = 0, h2 = 0;
    for (size_t p = 0; p + 1 < d.n; p += 8) {
        int c = d.p[p] >> 4 & 7, scale = 1 << (d.p[p] & 15), a = b.coef[size_t(2 * c)], e = b.coef[size_t(2 * c + 1)];
        for (int i = 0; i < 14; ++i) {
            size_t q = p + 1 + size_t(i / 2);
            if (q >= d.n) break;
            int n = i & 1 ? d.p[q] & 15 : d.p[q] >> 4;
            if (n > 7) n -= 16;
            int v = std::clamp((((n * scale) << 11) + 1024 + a * h1 + e * h2) >> 11, -32768, 32767);
            s.pcm.push_back(int16_t(v));
            h2 = h1; h1 = v;
        }
    }
    return s;
}

Buffer wav(const Sound& s) {
    uint32_t data = uint32_t(s.pcm.size() * 2);
    Buffer o;
    o.reserve(44 + data);
    auto tag = [&](const char* t) { o.insert(o.end(), t, t + 4); };
    auto le = [&](uint32_t v, int n) { for (int i = 0; i < n; ++i) o.push_back(uint8_t(v >> 8 * i)); };
    tag("RIFF"); le(36 + data, 4); tag("WAVE"); tag("fmt "); le(16, 4); le(1, 2); le(s.channels, 2); le(s.rate, 4);
    le(s.rate * s.channels * 2, 4); le(s.channels * 2, 2); le(16, 2); tag("data"); le(data, 4);
    for (int16_t v : s.pcm) le(uint16_t(v), 2);
    return o;
}
}
