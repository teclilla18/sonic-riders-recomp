// Reads a GameCube disc image (.iso, .gcm, .rvz, .wia) without ever writing to it.
#pragma once
#include "common.h"

namespace ex {
struct DiscFile { std::string path; uint64_t offset; uint32_t size; };

struct Disc {
    virtual ~Disc() = default;
    virtual void read(uint64_t off, void* dst, size_t n) = 0;  // any thread; throws Bad
    uint64_t size = 0;
    std::string kind;       // "ISO", "RVZ", "WIA"
    std::string id, title;  // "GXEE8P", the name in the header
    int revision = 0;
    std::vector<DiscFile> files;  // the file system, plus the disc's own system areas under "sys/"
    Buffer get(const DiscFile& f) { Buffer b(f.size); if (f.size) read(f.offset, b.data(), b.size()); return b; }
    const DiscFile* find(std::string_view name) const {
        for (auto& f : files) if (f.path == name) return &f;
        return nullptr;
    }
};

// Throws Bad with a sentence for the player when the file can't be used.
std::unique_ptr<Disc> open_disc(const fs::path& image);
}
