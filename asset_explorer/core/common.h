// Shared pieces of the extractor: a bounds-checked view of big-endian bytes, hashing, small text helpers.
// Every reader works on untrusted files (damaged or modified discs), so nothing here reads without a check.
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ex {
namespace fs = std::filesystem;
using Buffer = std::vector<uint8_t>;

struct Bad : std::runtime_error { using std::runtime_error::runtime_error; };
struct Cancelled : std::runtime_error { Cancelled() : std::runtime_error("cancelled") {} };
struct WriteFailed : std::runtime_error { WriteFailed() : std::runtime_error("writing failed") {} };  // drive gone, or full in a way it doesn't say
struct DiskFull : std::runtime_error { DiskFull() : std::runtime_error("the drive is full") {} };

struct View {
    const uint8_t* p = nullptr;
    size_t n = 0;
    View() = default;
    View(const uint8_t* d, size_t s) : p(d), n(s) {}
    View(const Buffer& b) : p(b.data()), n(b.size()) {}
    const uint8_t* at(size_t o, size_t s) const {
        if (o > n || s > n - o) throw Bad("the data ends too early");
        return p + o;
    }
    View sub(size_t o, size_t s) const { return {at(o, s), s}; }
    View from(size_t o) const { return {at(o, 0), n - o}; }
    uint8_t u8(size_t o) const { return *at(o, 1); }
    uint16_t u16(size_t o) const { auto q = at(o, 2); return uint16_t(q[0] << 8 | q[1]); }
    int16_t s16(size_t o) const { return int16_t(u16(o)); }
    uint32_t u32(size_t o) const { auto q = at(o, 4); return uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | q[3]; }
    uint64_t u64(size_t o) const { return uint64_t(u32(o)) << 32 | u32(o + 4); }
    uint32_t le32(size_t o) const { auto q = at(o, 4); return uint32_t(q[3]) << 24 | uint32_t(q[2]) << 16 | uint32_t(q[1]) << 8 | q[0]; }
    float f32(size_t o) const { return std::bit_cast<float>(u32(o)); }
    bool is(size_t o, const char* tag) const { size_t k = std::strlen(tag); return o <= n && k <= n - o && !std::memcmp(p + o, tag, k); }
    std::string text(size_t o, size_t max) const {
        std::string s;
        for (; o < n && s.size() < max && p[o]; ++o) s += char(p[o]);
        return s;
    }
};

// 128-bit content hash (two 64-bit FNV-1a style lanes over 8-byte words): only used to notice identical data.
struct Hash {
    uint64_t a = 0xcbf29ce484222325ull, b = 0x9e3779b97f4a7c15ull;
    bool operator==(const Hash&) const = default;
    bool operator<(const Hash& o) const { return a != o.a ? a < o.a : b < o.b; }
    Hash& add(View v) {
        size_t i = 0;
        for (; i + 8 <= v.n; i += 8) { uint64_t w; std::memcpy(&w, v.p + i, 8); mix(w); }
        uint64_t w = 0;
        if (i < v.n) std::memcpy(&w, v.p + i, v.n - i);
        mix(w);
        mix(v.n);
        return *this;
    }
    Hash& add(uint64_t w) { mix(w); return *this; }
    Hash& add(const Hash& h) { mix(h.a); mix(h.b); return *this; }
private:
    void mix(uint64_t w) {
        a = (a ^ w) * 0x100000001b3ull; a ^= a >> 29;
        b = (b + w) * 0xff51afd7ed558ccdull; b ^= b >> 33;
    }
};

inline std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
inline std::string fmt(const char* f, ...) {
    va_list ap; va_start(ap, f);
    char buf[1024];
    int k = vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return std::string(buf, size_t(k < 0 ? 0 : k >= int(sizeof buf) ? int(sizeof buf) - 1 : k));
}

inline std::string json_text(std::string_view s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c < 0x20) o += fmt("\\u%04x", c);
        else o += char(c);
    }
    return o + '"';
}

// A file name every system accepts, from whatever the disc says.
inline std::string clean_name(std::string s) {
    for (auto& c : s) if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7e || std::strchr("<>:\"/\\|?*", c)) c = '_';
    while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
    if (s.size() > 80) s.resize(80);
    if (s.empty()) s = "unnamed";
    std::string stem = s.substr(0, s.find('.'));
    for (auto& c : stem) c = char(toupper((unsigned char)c));
    bool dev = stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
        (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && isdigit((unsigned char)stem[3]));
    return dev ? "_" + s : s;
}
}
