#include "data.h"

#include <algorithm>
#include <cmath>

#include "names.h"

namespace ex {
// ---- program tables. Found by what they look like, so a changed disc with the tables elsewhere still works.
static constexpr size_t kGearSize = 0x1D0, kGearCount = 41;
static size_t find_gears(View r) {
    auto good = [&](size_t o, size_t i) {
        size_t g = o + kGearSize * i;
        if (g + kGearSize > r.n) return false;
        uint8_t kind = r.p[g + 4], model = r.p[g + 5];
        if (kind > 2 || model > 99 || r.u16(g) > 1) return false;
        for (size_t l = 0; l < 3; ++l) {
            uint32_t air = r.u32(g + 0x68 + 0x1C * l), cost = r.u32(g + 0x74 + 0x1C * l);
            float boost = r.f32(g + 0x80 + 0x1C * l);
            if (air < 1000 || air > 100000000 || cost > air * 4 || !(boost > .1f && boost < 10)) return false;
        }
        return true;
    };
    for (size_t o = 0; o + kGearSize * 8 <= r.n; o += 4) {
        size_t i = 0;
        while (i < kGearCount && good(o, i)) ++i;
        if (i == kGearCount) return o;
    }
    return 0;
}

int gear_of_model(View r, unsigned model) {
    size_t t = find_gears(r);
    if (t) for (size_t i = 0; i < kGearCount; ++i) if (r.p[t + kGearSize * i + 5] == model) return int(i);
    return -1;
}

std::string gears_csv(View r) {
    size_t t = find_gears(r);
    if (!t) return {};
    struct F { const char* name; unsigned off; char type; };
    static const F top[]{{"acceleration", 0x0C, 'f'}, {"additive_speed_kmh", 0x10, 'k'}, {"offroad_speed", 0x14, 'f'}, {"speed_handling_multiplier", 0x18, 'f'},
        {"weight", 0x1C, 'f'}, {"extra_types", 0x20, 'x'}, {"turn_speed_loss", 0x24, 'f'}, {"turn_low_speed_multiplier", 0x28, 'f'}, {"turn_acceleration", 0x2C, 'f'},
        {"turn_max_radius", 0x30, 'f'}, {"drift_max_turn_radius", 0x34, 'f'}, {"drift_momentum", 0x38, 'f'}, {"drift_min_radius", 0x3C, 'f'}, {"drift_acceleration", 0x40, 'f'},
        {"drift_boost_frames", 0x50, 'i'}, {"air_gain_trick", 0x54, 'f'}, {"air_gain_shortcut", 0x58, 'f'}, {"air_gain_autorotate", 0x5C, 'f'}, {"special_flags", 0x60, 'x'},
        {"jump_air_multiplier", 0x64, 'f'}};
    static const F lvl[]{{"max_air", 0, 'i'}, {"passive_air_drain", 4, 'i'}, {"drift_air_cost", 8, 'i'}, {"boost_cost", 0xC, 'i'}, {"tornado_cost", 0x10, 'i'},
        {"drift_dash_speed_kmh", 0x14, 'k'}, {"boost_speed_kmh", 0x18, 'k'}};
    static const F end[]{{"stat_dash", 0xBC, 's'}, {"stat_limit", 0xBD, 's'}, {"stat_power", 0xBE, 's'}, {"stat_cornering", 0xBF, 's'}};
    std::string o = "number,name,kind,model_number,can_be_used_by";
    for (auto& f : top) o += std::string(",") + f.name;
    for (int l = 1; l <= 3; ++l) for (auto& f : lvl) o += fmt(",level%d_%s", l, f.name);
    for (auto& f : end) o += std::string(",") + f.name;
    o += "\r\n";
    auto cell = [&](size_t at, char type) {
        switch (type) {
        case 'f': return fmt(",%.6g", r.f32(at));
        case 'k': return fmt(",%.6g", r.f32(at) * 216.f);
        case 'i': return fmt(",%d", int(r.u32(at)));
        case 'x': return fmt(",0x%08X", r.u32(at));
        default: return fmt(",%d", int8_t(r.u8(at)));
        }
    };
    for (size_t i = 0; i < kGearCount; ++i) {
        size_t g = t + kGearSize * i;
        uint8_t k = r.u8(g + 4);
        std::string who;
        for (size_t c = 0; c < 17; ++c) if (r.u32(g) >> c & 1) who += (who.empty() ? "" : " / ") + std::string(kRacerIds[c]);
        o += fmt("%zu,%s,%s,%u,%s", i, kGears[i], k == 0 ? "board" : k == 1 ? "skates" : "bike", r.u8(g + 5), who.c_str());
        for (auto& f : top) o += cell(g + f.off, f.type);
        for (size_t l = 0; l < 3; ++l) for (auto& f : lvl) o += cell(g + 0x68 + 0x1C * l + f.off, f.type);
        for (auto& f : end) o += cell(g + f.off, f.type);
        o += "\r\n";
    }
    return o;
}

std::string characters_csv(View r) {
    for (size_t t = 0; t + 32 * 17 <= r.n; t += 4) {  // byte +3 of each record is the racer's file letter
        if (r.p[t + 3] != 'S' || r.p[t + 35] != 'T' || r.p[t + 67] != 'K' || r.p[t + 99] != 'A' || r.p[t + 131] != 'J') continue;
        std::string o = "number,name,type,file_letter,camera_height,speed_multiplier";
        for (const char* s : {"dash", "limit", "power", "cornering"}) for (int l = 1; l <= 4; ++l) o += fmt(",%s_%d", s, l);
        o += "\r\n";
        for (size_t i = 0; i < 17; ++i) {
            size_t c = t + 32 * i;
            uint8_t k = r.u8(c);
            o += fmt("%zu,%s,%s,%c,%.6g,%.6g", i, kRacerIds[i], k == 0 ? "speed" : k == 1 ? "fly" : k == 2 ? "power" : "?", isalnum(r.u8(c + 3)) ? r.u8(c + 3) : '?', r.f32(c + 8), r.f32(c + 12));
            for (size_t b = 16; b < 32; ++b) o += fmt(",%u", r.u8(c + b));
            o += "\r\n";
        }
        return o;
    }
    return {};
}

std::string program_strings(View d) {
    std::string o, cur;
    size_t start = 0;
    for (size_t i = 0; i <= d.n; ++i) {
        uint8_t c = i < d.n ? d.p[i] : 1;
        if (c >= 0x20 && c < 0x7f) { if (cur.empty()) start = i; cur += char(c); continue; }
        if (c == 0 && cur.size() >= 5) {
            size_t letters = size_t(std::count_if(cur.begin(), cur.end(), [](unsigned char x) { return isalpha(x) || x == ' '; }));
            if (letters * 2 >= cur.size()) o += fmt("%08zX  ", start) + cur + "\r\n";
        }
        cur.clear();
    }
    return o;
}

// ---- stage tables
std::string objects_csv(View d) {
    uint32_t h = d.u32(0), n = h & 0xffff;
    if (h >> 16 != 0x8000 || !n || 8 + size_t(n) * 48 > d.n) throw Bad("not an object list");
    std::string o = "number,object_id,x,y,z,turn_x,turn_y,turn_z,size_x,size_y,size_z,setting_1,setting_2,flags,setting_3\r\n";
    for (uint32_t i = 0; i < n; ++i) {
        size_t e = 8 + 48 * size_t(i);
        o += fmt("%u,%u", i, d.u16(e + 0));
        for (size_t k = 0; k < 9; ++k) { float v = d.f32(e + 12 + 4 * k); if (!std::isfinite(v)) throw Bad("not an object list"); o += fmt(",%.7g", v); }
        o += fmt(",%u,%u,0x%08X,%u\r\n", d.u8(e + 2), d.u8(e + 3), d.u32(e + 4), d.u32(e + 8));
    }
    return o;
}

std::string rails_csv(View d) {
    if (d.u32(0) != 0x01024743u) throw Bad("not a rail list");
    uint32_t n = d.u32(8);
    if (!n || n > 1000) throw Bad("not a rail list");
    std::string o = "rail,point,x,y,z\r\n";
    for (uint32_t i = 0; i < n; ++i) {
        size_t r = d.u32(12 + 4 * size_t(i)), pts = d.u32(r + 4), seg = d.u32(r);
        unsigned k = d.u16(r + 28);
        if (k < 2 || pts < seg || pts - seg != size_t(k - 1) * 28) throw Bad("not a rail list");
        for (unsigned j = 0; j < k; ++j) {
            size_t p = pts + 12 * size_t(j);
            float x = d.f32(p), y = d.f32(p + 4), z = d.f32(p + 8);
            if (!std::isfinite(x + y + z)) throw Bad("not a rail list");
            o += fmt("%u,%u,%.7g,%.7g,%.7g\r\n", i, j, x, y, z);
        }
    }
    return o;
}

std::string path_csv(View d) {
    if (d.u32(0) != 0x47430000u) throw Bad("not a path");
    size_t a = d.u32(8), b = d.u32(12);
    if (a < 0x24 || b <= a || b > d.n || (b - a) / 12 > 100000) throw Bad("not a path");
    std::string o = "point,x,y,z\r\n";
    for (size_t i = 0; a + 12 * (i + 1) <= b; ++i) {
        size_t p = a + 12 * i;
        float x = d.f32(p), y = d.f32(p + 4), z = d.f32(p + 8);
        if (!std::isfinite(x + y + z)) throw Bad("not a path");
        o += fmt("%zu,%.7g,%.7g,%.7g\r\n", i, x, y, z);
    }
    return o;
}

Buffer collision_glb(View d) {
    if (d.u32(0) != 0x01010001u) throw Bad("not collision data");
    unsigned n = d.u16(4);
    if (!n || 8 + 48 * size_t(n) > d.n) throw Bad("not collision data");
    std::map<unsigned, std::vector<Vec3>> kinds;
    for (unsigned i = 0; i < n; ++i) {
        size_t e = 8 + 48 * size_t(i), strips = d.u32(e + 16), verts = d.u32(e + 28);
        unsigned count = d.u8(e + 36), kind = d.u8(e + 37);
        for (unsigned s = 0; s < count; ++s) {
            unsigned strip = d.u16(strips + 4 * size_t(s)), tris = d.u16(strips + 4 * size_t(s) + 2), pts = strip ? tris + 2 : tris * 3;
            if (strip > 1) throw Bad("not collision data");
            std::vector<Vec3> v;
            for (unsigned k = 0; k < pts; ++k, verts += 12) {
                Vec3 p{d.f32(verts), d.f32(verts + 4), d.f32(verts + 8)};
                if (!std::isfinite(p[0] + p[1] + p[2])) throw Bad("not collision data");
                v.push_back(p);
            }
            auto& out = kinds[kind];
            for (unsigned k = 0; k < tris; ++k) {
                size_t a = strip ? k : 3 * size_t(k);
                bool odd = strip && (k & 1);
                out.push_back(v[a]); out.push_back(v[a + (odd ? 2 : 1)]); out.push_back(v[a + (odd ? 1 : 2)]);
            }
        }
    }
    std::vector<std::pair<std::string, std::vector<Vec3>>> g;
    for (auto& [k, v] : kinds) g.push_back({fmt("Collision kind %u", k), std::move(v)});
    return triangles_glb(g);
}

// ---- on-screen text: glyph numbers into a font sheet. Low byte: glyph; high byte - 0x40: how far the next letter is.
TextTable text_table(View d, unsigned sheet) {
    TextTable t;
    uint32_t n = d.u32(8);
    t.columns = d.u8(4); t.cell = d.u8(6);
    if (d.u16(0) != sheet || !t.cell || !t.columns || t.columns * t.cell > sheet || !n || n > 20000 || 12 + 4 * size_t(n) > d.n) throw Bad("not a text table");
    for (uint32_t i = 0; i < n; ++i) {
        size_t p = d.u32(12 + 4 * size_t(i));
        std::vector<uint16_t> s;
        for (;; p += 2) { uint16_t c = d.u16(p); if (c == 0x8000) break; s.push_back(c); if (s.size() > 20000) throw Bad("not a text table"); }
        t.lines.push_back(std::move(s));
    }
    return t;
}

Picture draw_text(const TextTable& t, const Picture& font, size_t first, size_t count) {
    static const uint16_t digits[10]{0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF};  // 3 x 5
    const unsigned pad = 8, left = 40, line = t.cell + 4;
    count = std::min(count, t.lines.size() - first);
    auto advance = [&](uint16_t c) { return c >= 0x8000 ? (c == 0x8003 ? t.cell : t.cell / 3 + 1) : c >> 8 >= 0x40 ? std::min<unsigned>((c >> 8) - 0x40, 2 * t.cell) : t.cell; };
    unsigned w = 0, h = pad;
    std::vector<unsigned> top;
    for (size_t i = 0; i < count; ++i) {
        top.push_back(h);
        unsigned x = 0;
        h += line;
        for (uint16_t c : t.lines[first + i]) { if (c == 0x8001) { x = 0; h += line; } else x += advance(c); w = std::max(w, x); }
        h += pad;
    }
    Picture out{std::min(w + left + 2 * t.cell, 8000u), h, {}};
    out.rgba.resize(size_t(out.w) * out.h * 4);
    for (size_t i = 0; i < out.rgba.size(); i += 4) { out.rgba[i] = 28; out.rgba[i + 1] = 30; out.rgba[i + 2] = 44; out.rgba[i + 3] = 255; }
    for (size_t i = 0; i < count; ++i) {
        std::string num = std::to_string(first + i);
        for (size_t k = 0; k < num.size(); ++k)
            for (unsigned b = 0; b < 15; ++b)
                if (digits[num[k] - '0'] >> (14 - b) & 1)
                    for (unsigned q = 0; q < 4; ++q) {
                        size_t px = pad / 2 + k * 8 + b % 3 * 2 + q % 2, py = top[i] + 4 + b / 3 * 2 + q / 2;
                        if (px < left && py < out.h) { uint8_t* o = &out.rgba[4 * (py * out.w + px)]; o[0] = 130; o[1] = 140; o[2] = 180; }
                    }
        unsigned x = left, y = top[i];
        for (uint16_t c : t.lines[first + i]) {
            if (c == 0x8001) { x = left; y += line; continue; }
            if (c < 0x8000) {
                unsigned g = c & (c >> 8 >= 0x40 ? 0xff : 0x3fff), sx = g % t.columns * t.cell, sy = g / t.columns * t.cell;
                for (unsigned v = 0; v < t.cell && sy + v < font.h && y + v < out.h; ++v)
                    for (unsigned u = 0; u < t.cell && sx + u < font.w && x + u < out.w; ++u) {
                        const uint8_t* s = &font.rgba[4 * ((sy + v) * size_t(font.w) + sx + u)];
                        uint8_t* o = &out.rgba[4 * ((y + v) * size_t(out.w) + x + u)];
                        for (int k = 0; k < 3; ++k) o[k] = uint8_t((s[k] * s[3] + o[k] * (255 - s[3])) / 255);
                    }
            }
            x += advance(c);
        }
    }
    return out;
}

std::string text_json(const TextTable& t) {
    std::string o = "{\n  \"about\": \"Letters are numbers of pictures in the font sheet (low byte: which one; high byte minus 64: its width). 32769: new line, 32770 / 32771: spaces.\",\n";
    o += fmt("  \"letter_size\": %u, \"letters_per_row\": %u,\n  \"texts\": [", t.cell, t.columns);
    for (size_t i = 0; i < t.lines.size(); ++i) {
        o += i ? ",\n    [" : "\n    [";
        for (size_t k = 0; k < t.lines[i].size(); ++k) o += fmt("%s%u", k ? "," : "", t.lines[i][k]);
        o += "]";
    }
    return o + "\n  ]\n}\n";
}

Picture banner_picture(View b) { return decode_gx(b.from(0x20), 5, 0, 96, 32); }
std::string banner_json(View b) {
    std::string o = "{";
    static const struct { const char* n; size_t o, s; } f[]{{"short_title", 0x1820, 32}, {"short_maker", 0x1840, 32}, {"title", 0x1860, 64}, {"maker", 0x18A0, 64}, {"description", 0x18E0, 128}};
    for (auto& x : f) {
        std::string s = b.text(x.o, x.s), u;
        for (unsigned char c : s) { if (c < 0x80) u += char(c); else { u += char(0xC0 | c >> 6); u += char(0x80 | (c & 0x3f)); } }  // Latin-1
        o += std::string(o.size() > 1 ? "," : "") + "\n  \"" + x.n + "\": " + json_text(u);
    }
    return o + "\n}\n";
}
}
