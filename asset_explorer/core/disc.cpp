#include "disc.h"

#include <algorithm>
#include <list>
#include <map>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "Lzma2Dec.h"
#include "LzmaDec.h"
#include "bzlib.h"
#include "zstd.h"

// bzip2 asks the program for this (its own checks failed; the block is reported as damaged by its caller)
extern "C" void bz_internal_error(int) {}

namespace ex {
namespace {
struct RawFile {
#ifdef _WIN32
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit RawFile(const fs::path& p) {
        h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER s;
        if (h == INVALID_HANDLE_VALUE || !GetFileSizeEx(h, &s)) throw Bad("The disc image can't be opened. Is it still there, and not in use by another program?");
        size = uint64_t(s.QuadPart);
    }
    ~RawFile() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    void read(uint64_t off, void* dst, size_t n) const {
        if (off > size || n > size - off) throw Bad("the disc image ends too early (incomplete copy?)");
        for (auto* d = static_cast<uint8_t*>(dst); n;) {
            OVERLAPPED o{};
            o.Offset = DWORD(off); o.OffsetHigh = DWORD(off >> 32);
            DWORD got = 0;
            if (!ReadFile(h, d, DWORD(std::min<size_t>(n, 1 << 24)), &got, &o) || !got) throw Bad("the disc image can't be read here (damaged drive or file?)");
            d += got; off += got; n -= got;
        }
    }
#else
    int h = -1;
    explicit RawFile(const fs::path& p) {
        h = ::open(p.c_str(), O_RDONLY);
        struct stat s;
        if (h < 0 || fstat(h, &s)) throw Bad("The disc image can't be opened. Is it still there?");
        size = uint64_t(s.st_size);
    }
    ~RawFile() { if (h >= 0) ::close(h); }
    void read(uint64_t off, void* dst, size_t n) const {
        if (off > size || n > size - off) throw Bad("the disc image ends too early (incomplete copy?)");
        for (auto* d = static_cast<uint8_t*>(dst); n;) {
            ssize_t got = pread(h, d, n, off_t(off));
            if (got <= 0) throw Bad("the disc image can't be read here (damaged drive or file?)");
            d += got; off += uint64_t(got); n -= size_t(got);
        }
    }
#endif
    RawFile(const RawFile&) = delete;
    uint64_t size = 0;
};

struct IsoDisc : Disc {
    RawFile f;
    explicit IsoDisc(const fs::path& p) : f(p) { size = f.size; kind = "ISO"; }
    void read(uint64_t off, void* dst, size_t n) override { f.read(off, dst, n); }
};

// ---- RVZ / WIA (Dolphin's docs/WiaAndRvz.md; same behaviour as tools/rvz2iso.py) ----
constexpr size_t kBlock = 0x8000;

struct Junk {  // the disc's padding generator (a lagged Fibonacci sequence)
    static constexpr size_t K = 521, J = 32, SEED = 17;
    uint32_t w[K];
    size_t pos = 0;
    explicit Junk(View seed) {
        for (size_t i = 0; i < SEED; ++i) w[i] = seed.u32(4 * i);
        for (size_t i = SEED; i < K; ++i) w[i] = (w[i - 17] << 23) ^ (w[i - 16] >> 9) ^ w[i - 1];
        for (auto& x : w) x = (x & 0xFF00FFFF) | ((x >> 2) & 0x00FF0000);
        for (int i = 0; i < 4; ++i) forward();
    }
    void forward() {
        for (size_t i = 0; i < J; ++i) w[i] ^= w[i + K - J];
        for (size_t i = J; i < K; ++i) w[i] ^= w[i - J];
    }
    uint8_t next() {
        if (pos == K * 4) { forward(); pos = 0; }
        uint8_t v = uint8_t(w[pos / 4] >> (24 - 8 * (pos % 4)));
        ++pos;
        return v;
    }
};

void* lz_alloc(ISzAllocPtr, size_t n) { return malloc(n); }
void lz_free(ISzAllocPtr, void* p) { free(p); }
const ISzAlloc kAlloc{lz_alloc, lz_free};

struct WiaDisc : Disc {
    RawFile f;
    bool rvz = false;
    uint32_t method = 0, chunk = 0;
    Buffer cdata, dhead;
    struct Raw { uint64_t off, size; uint32_t group, count; };
    std::vector<Raw> raws;
    struct Group { uint64_t off; uint32_t size, packed; bool compressed; };
    std::vector<Group> groups;
    std::mutex m;
    std::list<std::pair<uint64_t, std::shared_ptr<Buffer>>> cache;  // newest first

    // `n` is the size the result must have; exact=false lets it be shorter (packed RVZ data)
    Buffer unpack(View d, size_t n, bool exact = true) const {
        Buffer out(n);
        size_t got = 0;
        switch (method) {
        case 0: if (d.n < n) throw Bad("damaged disc image block"); std::memcpy(out.data(), d.p, n); return out;
        case 1:
            for (size_t p = 0; p + 28 <= d.n;) {
                uint32_t o = d.u32(p), s = d.u32(p + 4);
                p += 8;
                if (o > n || s > n - o) throw Bad("damaged disc image block");
                std::memcpy(out.data() + o, d.at(p, s), s);
                p += s;
            }
            return out;
        case 2: {
            unsigned len = unsigned(n);
            if (BZ2_bzBuffToBuffDecompress(reinterpret_cast<char*>(out.data()), &len, reinterpret_cast<char*>(const_cast<uint8_t*>(d.p)), unsigned(d.n), 0, 0) != BZ_OK)
                throw Bad("damaged disc image block");
            got = len;
            break;
        }
        case 3: {
            SizeT dl = n, sl = d.n;
            ELzmaStatus st;
            if (cdata.size() < 5 || LzmaDecode(out.data(), &dl, d.p, &sl, cdata.data(), 5, LZMA_FINISH_ANY, &st, &kAlloc) != SZ_OK) throw Bad("damaged disc image block");
            got = dl;
            break;
        }
        case 4: {
            SizeT dl = n, sl = d.n;
            ELzmaStatus st;
            if (cdata.empty() || Lzma2Decode(out.data(), &dl, d.p, &sl, cdata[0], LZMA_FINISH_ANY, &st, &kAlloc) != SZ_OK) throw Bad("damaged disc image block");
            got = dl;
            break;
        }
        case 5: {
            size_t r = ZSTD_decompress(out.data(), n, d.p, d.n);
            if (ZSTD_isError(r)) throw Bad("damaged disc image block");
            got = r;
            break;
        }
        default: throw Bad("This disc image uses a compression this app doesn't know.");
        }
        if (exact && got != n) throw Bad("damaged disc image block");
        out.resize(got);
        return out;
    }

    Buffer load_group(size_t i, uint64_t disc_off, size_t n) const {
        if (i >= groups.size()) throw Bad("damaged disc image (block list)");
        const Group& g = groups[i];
        if (!g.size) return Buffer(n);
        Buffer d(g.size);
        f.read(g.off, d.data(), d.size());
        if (g.compressed) d = unpack(d, g.packed ? g.packed : n);
        if (!g.packed) { if (d.size() < n) throw Bad("damaged disc image block"); d.resize(n); return d; }
        Buffer out;
        out.reserve(n);
        View v(d);
        for (size_t p = 0; out.size() < n;) {
            uint32_t s = v.u32(p);
            p += 4;
            bool junk = s & 0x80000000u;
            s &= 0x7fffffffu;
            if (s > n - out.size()) throw Bad("damaged disc image block");
            if (junk) {
                Junk j(v.sub(p, Junk::SEED * 4));
                p += Junk::SEED * 4;
                for (uint64_t k = (disc_off + out.size()) % kBlock; k; --k) j.next();
                for (uint32_t k = 0; k < s; ++k) out.push_back(j.next());
            } else {
                auto* q = v.at(p, s);
                out.insert(out.end(), q, q + s);
                p += s;
            }
        }
        return out;
    }

    std::shared_ptr<Buffer> group(size_t i, uint64_t disc_off, size_t n) {
        {
            std::lock_guard l(m);
            for (auto it = cache.begin(); it != cache.end(); ++it)
                if (it->first == i) { cache.splice(cache.begin(), cache, it); return cache.front().second; }
        }
        auto b = std::make_shared<Buffer>(load_group(i, disc_off, n));
        std::lock_guard l(m);
        cache.emplace_front(i, b);
        while (cache.size() > 1 && cache.size() * uint64_t(chunk) > (64u << 20)) cache.pop_back();
        return b;
    }

    explicit WiaDisc(const fs::path& p) : f(p) {
        uint8_t h1[0x48];
        f.read(0, h1, sizeof h1);
        View a(h1, sizeof h1);
        rvz = a.is(0, "RVZ\1");
        kind = rvz ? "RVZ" : "WIA";
        size = a.u64(0x24);
        uint32_t h2n = a.u32(12);
        if (h2n < 0xDC || h2n > 0x10000) throw Bad("This disc image is damaged (its header can't be read).");
        Buffer h2(h2n);
        f.read(0x48, h2.data(), h2n);
        View b(h2);
        method = b.u32(4);
        chunk = b.u32(12);
        if (b.u32(0) != 1 || b.u32(0x90)) throw Bad("This is a Wii disc image. Sonic Riders for the GameCube is needed.");
        if (!chunk || chunk % kBlock || chunk > (64u << 20)) throw Bad("This disc image is damaged (block size).");
        dhead.assign(h2.begin() + 0x10, h2.begin() + 0x90);
        cdata.assign(h2.begin() + 0xD5, h2.begin() + 0xD5 + std::min<size_t>(h2[0xD4], 7));
        uint32_t nraw = b.u32(0xB4), ngrp = b.u32(0xC4);
        size_t gsz = rvz ? 12 : 8;
        if (nraw > 0x10000 || ngrp > 0x1000000) throw Bad("This disc image is damaged (block list).");
        auto table = [&](uint64_t off, uint32_t csz, size_t n) { Buffer c(csz); f.read(off, c.data(), csz); return unpack(c, n); };
        Buffer re = table(b.u64(0xB8), b.u32(0xC0), size_t(nraw) * 24), ge = table(b.u64(0xC8), b.u32(0xD0), ngrp * gsz);
        View r(re), g(ge);
        for (uint32_t i = 0; i < nraw; ++i) raws.push_back({r.u64(24 * i), r.u64(24 * i + 8), r.u32(24 * i + 16), r.u32(24 * i + 20)});
        std::sort(raws.begin(), raws.end(), [](auto& x, auto& y) { return x.off < y.off; });
        for (uint32_t i = 0; i < ngrp; ++i) {
            uint32_t s = g.u32(gsz * i + 4);
            groups.push_back({uint64_t(g.u32(gsz * i)) * 4, rvz ? s & 0x7fffffffu : s, rvz ? g.u32(gsz * i + 8) : 0, rvz ? bool(s >> 31) : true});
        }
    }

    void read(uint64_t off, void* dst, size_t n) override {
        if (off > size || n > size - off) throw Bad("the disc image ends too early (incomplete copy?)");
        auto* d = static_cast<uint8_t*>(dst);
        while (n) {
            if (off < dhead.size()) {
                size_t k = std::min<uint64_t>(n, dhead.size() - off);
                std::memcpy(d, dhead.data() + off, k);
                d += k; off += k; n -= k;
                continue;
            }
            const Raw* r = nullptr;
            uint64_t next = size;
            for (auto& x : raws) {
                if (off >= x.off && off < x.off + x.size) { r = &x; break; }
                if (x.off > off) { next = std::min(next, x.off); break; }
            }
            if (!r) {
                size_t k = size_t(std::min<uint64_t>(n, next - off));
                std::memset(d, 0, k);
                d += k; off += k; n -= k;
                continue;
            }
            uint64_t start = r->off - r->off % kBlock, end = std::min(r->off + r->size, size);
            uint64_t i = (off - start) / chunk, gs = start + i * chunk;
            size_t gn = size_t(std::min<uint64_t>(chunk, end - gs));
            if (i >= r->count) throw Bad("damaged disc image (block list)");
            auto b = group(size_t(r->group + i), gs, gn);
            size_t k = size_t(std::min<uint64_t>(n, gs + gn - off));
            std::memcpy(d, b->data() + (off - gs), k);
            d += k; off += k; n -= k;
        }
    }
};

void read_file_system(Disc& d) {
    uint8_t h[0x440];
    if (d.size < sizeof h) throw Bad("This file is too small to be a disc image.");
    d.read(0, h, sizeof h);
    View v(h, sizeof h);
    if (v.u32(0x18) == 0x5D1C9EA3u) throw Bad("This is a Wii disc image. Sonic Riders for the GameCube is needed.");
    if (v.u32(0x1C) != 0xC2339F3Du) throw Bad("This file is not a GameCube disc image. Pick your Sonic Riders .iso, .gcm, .rvz or .wia file.");
    d.id = v.text(0, 6);
    for (auto& c : d.id) if (!isalnum((unsigned char)c)) c = '?';
    d.revision = v.u8(7);
    d.title = v.text(0x20, 0x60);
    uint32_t dol = v.u32(0x420), fst = v.u32(0x424), fstn = v.u32(0x428);
    if (fstn < 12 || fstn > (16u << 20) || uint64_t(fst) + fstn > d.size) throw Bad("The disc image is damaged: its list of files can't be read.");
    Buffer t(fstn);
    d.read(fst, t.data(), fstn);
    View f(t);
    // the system areas, so that really everything is there
    d.files.push_back({"sys/boot.bin", 0, 0x440});
    d.files.push_back({"sys/bi2.bin", 0x440, 0x2000});
    uint8_t al[0x20];
    d.read(0x2440, al, sizeof al);
    uint64_t asz = 0x20ull + View(al, 32).u32(0x14) + View(al, 32).u32(0x18);
    if (asz < (4u << 20)) d.files.push_back({"sys/apploader.img", 0x2440, uint32_t(asz)});
    Buffer dh(0x100);
    d.read(dol, dh.data(), dh.size());
    uint64_t dsz = 0x100;
    for (int i = 0; i < 18; ++i) dsz = std::max<uint64_t>(dsz, uint64_t(View(dh).u32(4 * i)) + View(dh).u32(0x90 + 4 * i));
    if (dsz < (24u << 20)) d.files.push_back({"sys/main.dol", dol, uint32_t(dsz)});
    d.files.push_back({"sys/fst.bin", fst, fstn});
    uint32_t n = f.u32(8);
    if (!n || uint64_t(n) * 12 > fstn) throw Bad("The disc image is damaged: its list of files can't be read.");
    View names = f.from(size_t(n) * 12);
    std::vector<std::pair<uint32_t, std::string>> dirs{{n, ""}};
    for (uint32_t i = 1; i < n; ++i) {
        while (dirs.size() > 1 && i >= dirs.back().first) dirs.pop_back();
        uint32_t w = f.u32(12 * i), a = f.u32(12 * i + 4), b = f.u32(12 * i + 8);
        std::string name = clean_name(names.text(w & 0xffffff, 200));
        if (w >> 24) { dirs.push_back({std::min(b, n), dirs.back().second + name + "/"}); continue; }
        d.files.push_back({dirs.back().second + name, a, b});
    }
}
}  // namespace

std::unique_ptr<Disc> open_disc(const fs::path& image) {
    uint8_t m[4]{};
    { RawFile f(image); if (f.size < 4) throw Bad("This file is empty."); f.read(0, m, 4); }
    std::unique_ptr<Disc> d;
    View v(m, 4);
    if (v.is(0, "RVZ\1") || v.is(0, "WIA\1")) d = std::make_unique<WiaDisc>(image);
    else if (v.is(0, "CISO") || v.u32(0) == 0x01C00BB1u /* GCZ, little-endian B10BC001 */)
        throw Bad("This kind of compressed disc image isn't supported. In Dolphin, right-click the game, pick \"Convert File\" and make an ISO or RVZ.");
    else d = std::make_unique<IsoDisc>(image);
    read_file_system(*d);
    return d;
}
}
