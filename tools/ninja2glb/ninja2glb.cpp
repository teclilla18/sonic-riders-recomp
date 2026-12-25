// ninja2glb: convert a Ninja GameCube model (.gno) and its GVR textures into a skinned glTF binary (.glb).
//
// Used to bring authored character / Extreme Gear packages into Riders Rebuilt (docs/notes/custom-characters.md).
// The model reader (gear_icon.cpp) and the GLB writer (glb_writer.inc) are the launcher model exporter's own code
// (codex/modkit), so a converted package is read exactly like the game's racer models. Nothing from any disc is
// read: input is the package's files only.
//
//   ninja2glb <out.glb> <model.gno> <texture folder> [--rigid] [--clips <folder with .gnm files>]...
//
// --clips (repeatable): every .gnm in the folder becomes a glTF animation named after the file (e.g. "BD 00 - Silver"),
// sampled twice per motion frame with linear steps by the exporter's own motion reader (modkit_motion.h), in sorted
// file-name order. Byte-identical files are stored once; the duplicates are listed in the GLB's
// extras.clip_aliases so every name still resolves.
//
// Textures are found in the folder by the names in the model's NGTL chunk. --rigid writes no skin (gear models
// whose parts are fixed to their nodes). Build: tools/ninja2glb/build.ps1 (host compiler, no game files).
#include "gear_icon.h"
#include "modkit_motion.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../runtime/src/third_party/stb_image_write.h"

// ---- GX texture decoding (GameCube texture formats; GVR flags byte in bits 8-15 of fmt) ----
namespace {
uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

void rgb565(uint8_t* o, uint16_t v) {
    o[0] = uint8_t((v >> 11 & 31) * 255 / 31);
    o[1] = uint8_t((v >> 5 & 63) * 255 / 63);
    o[2] = uint8_t((v & 31) * 255 / 31);
    o[3] = 255;
}
void rgb5a3(uint8_t* o, uint16_t v) {
    if (v & 0x8000) {
        o[0] = uint8_t((v >> 10 & 31) * 255 / 31);
        o[1] = uint8_t((v >> 5 & 31) * 255 / 31);
        o[2] = uint8_t((v & 31) * 255 / 31);
        o[3] = 255;
    } else {
        o[0] = uint8_t((v >> 8 & 15) * 17);
        o[1] = uint8_t((v >> 4 & 15) * 17);
        o[2] = uint8_t((v & 15) * 17);
        o[3] = uint8_t((v >> 12 & 7) * 255 / 7);
    }
}
void ia8(uint8_t* o, uint16_t v) { o[0] = o[1] = o[2] = uint8_t(v & 255); o[3] = uint8_t(v >> 8); }
void palette_colour(uint8_t* o, uint16_t v, unsigned pfmt) {
    if (pfmt == 0) ia8(o, v);
    else if (pfmt == 1) rgb565(o, v);
    else rgb5a3(o, v);
}

size_t blocks(unsigned w, unsigned h, unsigned bw, unsigned bh) { return size_t((w + bw - 1) / bw) * ((h + bh - 1) / bh); }

void decode_cmpr_block(uint8_t* rgba, unsigned w, unsigned h, unsigned x0, unsigned y0, const uint8_t* s) {
    uint16_t c0 = be16(s), c1 = be16(s + 2);
    uint8_t pal[4][4];
    rgb565(pal[0], c0);
    rgb565(pal[1], c1);
    for (int k = 0; k < 3; ++k) {
        if (c0 > c1) {
            pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        } else {
            pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = pal[2][k];
        }
    }
    pal[2][3] = 255;
    pal[3][3] = c0 > c1 ? 255 : 0;
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 4; ++x) {
            unsigned px = x0 + x, py = y0 + y;
            if (px >= w || py >= h) continue;
            unsigned idx = s[4 + y] >> (6 - 2 * x) & 3;
            memcpy(rgba + 4 * (size_t(py) * w + px), pal[idx], 4);
        }
}
} // namespace

extern "C" int modkit_decode_gx_texture(uint8_t* rgba, const uint8_t* bytes, unsigned fmt_flags, unsigned w,
                                       unsigned h, size_t available) {
    const unsigned fmt = fmt_flags & 255, flags = fmt_flags >> 8;
    const uint8_t* s = bytes;
    const uint8_t* end = bytes + available;
    auto need = [&](size_t n) { return size_t(end - s) >= n; };
    const uint8_t* palette = nullptr;
    unsigned pfmt = flags >> 4 & 3;
    if (fmt == 8 || fmt == 9 || fmt == 10) {
        if (!(flags & 8)) return 0;  // palette outside the file: not supported
        size_t entries = fmt == 8 ? 16 : fmt == 9 ? 256 : 16384;
        if (!need(entries * 2)) return 0;
        palette = s;
        s += entries * 2;
    }
    switch (fmt) {
    case 4: case 5: case 3:  // RGB565, RGB5A3, IA8: 4x4 blocks of 16-bit texels
        if (!need(blocks(w, h, 4, 4) * 32)) return 0;
        for (unsigned by = 0; by < h; by += 4)
            for (unsigned bx = 0; bx < w; bx += 4, s += 32)
                for (unsigned i = 0; i < 16; ++i) {
                    unsigned px = bx + i % 4, py = by + i / 4;
                    if (px >= w || py >= h) continue;
                    uint8_t* o = rgba + 4 * (size_t(py) * w + px);
                    uint16_t v = be16(s + 2 * i);
                    if (fmt == 4) rgb565(o, v); else if (fmt == 5) rgb5a3(o, v); else ia8(o, v);
                }
        return 1;
    case 6:  // RGBA8: 4x4 blocks, AR then GB halves
        if (!need(blocks(w, h, 4, 4) * 64)) return 0;
        for (unsigned by = 0; by < h; by += 4)
            for (unsigned bx = 0; bx < w; bx += 4, s += 64)
                for (unsigned i = 0; i < 16; ++i) {
                    unsigned px = bx + i % 4, py = by + i / 4;
                    if (px >= w || py >= h) continue;
                    uint8_t* o = rgba + 4 * (size_t(py) * w + px);
                    o[3] = s[2 * i]; o[0] = s[2 * i + 1]; o[1] = s[32 + 2 * i]; o[2] = s[32 + 2 * i + 1];
                }
        return 1;
    case 8:  // C4: 8x8 blocks of 4-bit indices
        if (!need(blocks(w, h, 8, 8) * 32)) return 0;
        for (unsigned by = 0; by < h; by += 8)
            for (unsigned bx = 0; bx < w; bx += 8, s += 32)
                for (unsigned i = 0; i < 64; ++i) {
                    unsigned px = bx + i % 8, py = by + i / 8;
                    if (px >= w || py >= h) continue;
                    unsigned idx = s[i / 2] >> (i & 1 ? 0 : 4) & 15;
                    palette_colour(rgba + 4 * (size_t(py) * w + px), be16(palette + 2 * idx), pfmt);
                }
        return 1;
    case 9:  // C8: 8x4 blocks of 8-bit indices
        if (!need(blocks(w, h, 8, 4) * 32)) return 0;
        for (unsigned by = 0; by < h; by += 4)
            for (unsigned bx = 0; bx < w; bx += 8, s += 32)
                for (unsigned i = 0; i < 32; ++i) {
                    unsigned px = bx + i % 8, py = by + i / 8;
                    if (px >= w || py >= h) continue;
                    palette_colour(rgba + 4 * (size_t(py) * w + px), be16(palette + 2 * s[i]), pfmt);
                }
        return 1;
    case 14:  // CMPR: 8x8 blocks of four 4x4 DXT1 sub-blocks
        if (!need(blocks(w, h, 8, 8) * 32)) return 0;
        for (unsigned by = 0; by < h; by += 8)
            for (unsigned bx = 0; bx < w; bx += 8)
                for (unsigned sub = 0; sub < 4; ++sub, s += 8)
                    decode_cmpr_block(rgba, w, h, bx + sub % 2 * 4, by + sub / 2 * 4, s);
        return 1;
    default:
        return 0;
    }
}

using modkit::Motion;
namespace modkit { inline constexpr unsigned kShoeVertexGrid = 1024; }  // modkit_shoes.h (shoe ids; unused here)
#include "glb_writer.inc"

namespace {
std::vector<uint8_t> read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + p.string());
    return {std::istreambuf_iterator<char>(in), {}};
}
uint32_t le32(const std::vector<uint8_t>& b, size_t o) { return b[o] | b[o + 1] << 8 | b[o + 2] << 16 | uint32_t(b[o + 3]) << 24; }
void put_le32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> 8 * i)); }
void put_be32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 3; i >= 0; --i) b.push_back(uint8_t(v >> 8 * i)); }

// Texture names in NGTL order (the model's texture indices).
std::vector<std::string> texture_names(const std::vector<uint8_t>& gno) {
    std::vector<std::string> out;
    for (size_t pos = 0; pos + 8 <= gno.size();) {
        uint32_t size = le32(gno, pos + 4);
        if (!memcmp(&gno[pos], "NGTL", 4)) {
            std::string cur;
            for (size_t i = pos + 8; i < pos + 8 + size && i < gno.size(); ++i) {
                if (gno[i] >= 0x20 && gno[i] < 0x7f) cur += char(gno[i]);  // names are printable; header words are not
                else { if (cur.size() > 4 && cur.ends_with(".gvr")) out.push_back(cur); cur.clear(); }
            }
            return out;
        }
        if (!memcmp(&gno[pos], "NEND", 4)) break;
        pos += 8 + size;
    }
    return out;
}

fs::path find_ci(const fs::path& dir, const std::string& name) {
    auto lower = [](std::string s) { for (auto& c : s) c = char(std::tolower((unsigned char)c)); return s; };
    for (const auto& e : fs::directory_iterator(dir))
        if (lower(e.path().filename().string()) == lower(name)) return e.path();
    throw std::runtime_error("texture " + name + " not found in " + dir.string());
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 4) {
        std::cerr << "usage: ninja2glb <out.glb> <model.gno> <texture folder> [--rigid]\n";
        return 2;
    }
    bool rigid = false;
    std::vector<fs::path> clip_dirs;
    for (int i = 4; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--rigid") rigid = true;
        else if (a == "--clips" && i + 1 < argc) clip_dirs.push_back(argv[++i]);
        else throw std::runtime_error("unknown option " + a);
    }
    std::vector<uint8_t> data = read_file(argv[2]);
    // Append the textures as the game's racer packs carry them: GCIX {size 8, index} + the GVRT chunk.
    auto names = texture_names(data);
    for (size_t i = 0; i < names.size(); ++i) {
        auto gvr = read_file(find_ci(argv[3], names[i]));
        if (gvr.size() < 32 || memcmp(gvr.data(), "GCIX", 4) || memcmp(gvr.data() + 16, "GVRT", 4))
            throw std::runtime_error(names[i] + " is not a GCIX/GVRT texture");
        data.insert(data.end(), {'G', 'C', 'I', 'X'});
        put_le32(data, 8);
        put_be32(data, uint32_t(i));  // index = position in NGTL, not the file's own global index
        put_be32(data, 0);
        data.insert(data.end(), gvr.begin() + 16, gvr.end());
    }
    modkit::Model model = modkit::read_racer_model(data);
    modkit::read_racer_textures(data, model);
    for (auto& mesh : model.meshes) mesh.gear = false;  // a separate file: nothing is split off as "gear"
    size_t verts = 0;
    for (const auto& m : model.meshes) verts += m.vertices.size();
    Glb glb;
    size_t clips = 0, aliases = 0;
    std::string alias_json;
    for (const auto& dir : clip_dirs) {
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(dir))
            if (e.path().extension() == ".gnm") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        std::vector<std::pair<std::vector<uint8_t>, std::string>> seen;
        for (const auto& f : files) {
            auto bytes = read_file(f);
            std::string name = f.stem().string();
            auto same = std::find_if(seen.begin(), seen.end(), [&](const auto& p) { return p.first == bytes; });
            if (same != seen.end()) {
                alias_json += std::string(alias_json.empty() ? "" : ",") + "\"" + name + "\":\"" + same->second + "\"";
                ++aliases;
                continue;
            }
            glb.add_animation(model, modkit::read_motion_file({std::span<const uint8_t>(bytes)}, model.bones.size()), name);
            seen.emplace_back(std::move(bytes), name);
            ++clips;
        }
    }
    if (!alias_json.empty()) glb.extra_json = ",\"extras\":{\"clip_aliases\":{" + alias_json + "}}";
    glb.save(argv[1], model, !rigid);
    if (clips) std::cout << clips << " clips embedded, " << aliases << " byte-identical duplicates kept as aliases\n";
    std::cout << argv[1] << ": " << model.bones.size() << " nodes, " << model.meshes.size() << " meshes, " << verts
              << " vertices, " << names.size() << " textures\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "ninja2glb: " << e.what() << "\n";
    return 1;
}
