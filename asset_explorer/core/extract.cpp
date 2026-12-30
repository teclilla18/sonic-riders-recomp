#include "extract.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <exception>
#include <cmath>
#include <set>
#include <thread>
#include <unordered_map>

#include "data.h"
#include "extras.h"
#include "movie.h"
#include "names.h"
#include "ninja.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace ex {
const CategoryInfo kCategoryInfo[kCategories] = {
    {"disc", "Original disc files", "Every file exactly as it is on the disc, and the game program", 1400},
    {"parts", "Unpacked parts", "The pieces inside the game's packed files, in the game's own formats", 370},
    {"pictures", "Pictures", "Textures, menus, HUD, fonts and the game's texts as PNG", 170},
    {"models", "3D models", "Tracks, racers, gears and objects as .glb", 1100},
    {"animations", "Animations", "Racer, object and story scene animations (.glb), and cameras (.json)", 780},
    {"sounds", "Music, voices and sounds", "Every song, voice and sound effect as WAV", 1350},
    {"movies", "Movies", "The videos as .mp4", 540},
    {"data", "Lists and numbers", "Gear and racer numbers, object lists, rails, collision", 20},
    {"extras", "Riders Rebuilt's own extras", "Added gears, Running Gear with its moves, effects and voices, with credits", 80}};

namespace {
enum Status { kConverted, kRawOnly, kFailed, kNotChosen, kEmpty, kNotReached };
const char* const kStatus[] = {"converted", "raw only", "failed", "not chosen", "empty", "not reached"};

struct Row { std::string source, part, type, output, note; std::string unpacked; uint64_t offset = 0, size = 0; Status status = kRawOnly; bool in_actor = false; };

std::string slashless(std::string s) { for (auto& c : s) if (c == '/') c = '\\'; return s; }

// ------------------------------------------------------------------ writing
struct Output {
    fs::path root;
    std::atomic<uint64_t> bytes{0};
    std::mutex m;
    std::set<std::string> made;

    static fs::path native(const fs::path& p) {
#ifdef _WIN32
        std::wstring s = fs::absolute(p).make_preferred().wstring();
        if (s.starts_with(L"\\\\?\\")) return s;
        if (s.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + s.substr(2);
        return L"\\\\?\\" + s;
#else
        return p;
#endif
    }
    static bool full(int e) {
#ifdef _WIN32
        DWORD w = GetLastError();
        if (w == ERROR_DISK_FULL || w == ERROR_HANDLE_DISK_FULL) return true;
#endif
        return e == ENOSPC
#ifdef EDQUOT
            || e == EDQUOT
#endif
            ;
    }
    fs::path place(const std::string& rel) {
        fs::path p = native(root / fs::path(rel));
        std::string dir = rel.substr(0, rel.rfind('/') == std::string::npos ? 0 : rel.rfind('/'));
        std::lock_guard l(m);
        if (made.insert(dir).second) {
            std::error_code e;
            fs::create_directories(p.parent_path(), e);
            if (e) { if (e == std::errc::no_space_on_device || full(e.value())) throw DiskFull(); throw Bad("the folder can't be made: " + e.message()); }
        }
        return p;
    }
    struct File {
        FILE* f;
        fs::path p;
        Output& o;
        uint64_t n = 0;
        bool good = false;
        File(Output& out, const std::string& rel) : p(out.place(rel)), o(out) {
#ifdef _WIN32
            SetLastError(0);
            f = _wfopen(p.c_str(), L"wb");
#else
            f = fopen(p.c_str(), "wb");
#endif
            if (!f) { if (full(errno)) throw DiskFull(); throw Bad("the file can't be written (is it open in another program?)"); }
        }
        void write(const void* d, size_t k) {
            errno = 0;
            if (k && fwrite(d, 1, k, f) != k) fail();
            n += k;
        }
        [[noreturn]] void fail() { if (full(errno)) throw DiskFull(); throw WriteFailed(); }
        void done() {
            errno = 0;
            FILE* g = f;
            f = nullptr;
            if (fclose(g)) { f = nullptr; fail(); }
            good = true;
            o.bytes += n;
        }
        ~File() {
            if (f) fclose(f);
            if (!good) { std::error_code e; fs::remove(p, e); }
        }
    };
    void write(const std::string& rel, View d) { File f(*this, rel); f.write(d.p, d.n); f.done(); }
    void write(const std::string& rel, const std::string& s) { write(rel, View(reinterpret_cast<const uint8_t*>(s.data()), s.size())); }
};

// ------------------------------------------------------------------ one disc file, taken apart
struct Piece {
    Part part;
    std::string kind, name;           // "model", "animation", ...; the original name when kept
    std::vector<TextureRef> textures; // kind "textures"
    std::vector<std::string> wants;   // kind "model": texture names
    int nodes = 0, max_id = -1;       // model: skeleton size; animation: highest joint it moves
    uint32_t tris = 0;
};
struct Archive {
    const DiscFile* file = nullptr;
    std::string stem;
    Buffer data;
    std::vector<Piece> pieces;
    View view(const Piece& p) const { return View(data).sub(p.part.offset, p.part.size); }
    std::string id(const Piece& p) const { return fmt("%u.%u.%u", p.part.group, p.part.type, p.part.slot); }
};

std::string stem_of(const std::string& path) {
    std::string s = path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1);
    return s.substr(0, s.rfind('.'));
}
std::string without_ext(const std::string& s) { size_t d = s.rfind('.'); return d == std::string::npos ? s : s.substr(0, d); }
std::string lower(std::string s) { for (auto& c : s) c = char(tolower((unsigned char)c)); return s; }
bool number(const std::string& s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return isdigit(c); }); }

const char* part_ext(const Piece& p) {
    if (p.kind == "model") return "gno";
    if (p.kind == "animation") return "gnm";
    if (p.kind == "surface animation") return "gnv";
    if (p.kind == "face shapes") return "gng";
    if (p.kind == "face animation") return "gnf";
    if (p.kind == "camera") return "gnd";
    if (p.kind == "textures") return "gvrset";
    return "bin";
}

Archive take_apart(const DiscFile* file, Buffer raw) {
    Archive a;
    a.file = file;
    a.stem = stem_of(file->path);
    a.data = is_packed(raw) ? unpack(raw) : std::move(raw);
    for (auto& part : archive_parts(a.data)) {
        Piece p{part, "", "", {}, {}, 0, -1, 0};
        if (!part.size) { p.kind = "empty"; a.pieces.push_back(p); continue; }
        View v = View(a.data).sub(part.offset, part.size);
        try {
            if (v.is(0, "NGIF")) {
                Chunks c = read_chunks(v);
                p.name = clean_name(c.name.empty() ? "x" : c.name);
                if (c.name.empty()) p.name.clear();
                if (c.has("NGOB")) {
                    p.kind = "model";
                    size_t obj = c.base + v.u32(c.at["NGOB"] + 8);
                    p.nodes = int(v.u32(obj + 40));
                    if (c.has("NGTL")) {
                        size_t l = c.base + v.u32(c.at["NGTL"] + 8);
                        for (uint32_t i = 0, n = std::min(v.u32(l), 1024u); i < n; ++i)
                            p.wants.push_back(lower(without_ext(v.text(c.base + v.u32(c.base + v.u32(l + 4) + 20 * size_t(i) + 4), 120))));
                    }
                } else if (c.has("NGMO")) {
                    p.kind = "animation";
                    size_t h = c.base + v.u32(c.at["NGMO"] + 8), t = c.base + v.u32(h + 16);
                    for (uint32_t i = 0, n = std::min(v.u32(h + 12), 65536u); i < n; ++i) p.max_id = std::max(p.max_id, int(v.u32(t + 40 * size_t(i) + 8) & 0xffff));
                } else if (c.has("NGMA")) p.kind = "surface animation";
                else if (c.has("NGMT")) p.kind = "face shapes";
                else if (c.has("NGMM")) p.kind = "face animation";
                else if (c.has("NGCA") || c.has("NGMC")) p.kind = "camera";
                else p.kind = "unknown model data";
            } else {
                p.textures = texture_set(v);
                if (!p.textures.empty()) p.kind = "textures";
                else switch (v.n >= 16 ? v.u32(0) : 0) {
                    case 0x01024743: p.kind = "rails"; break;
                    case 0x47430000: p.kind = "path"; break;
                    case 0x01010001: p.kind = "collision"; break;
                    case 0x028001E0: p.kind = "screen layout"; break;
                    case 0x4F324453: p.kind = "object settings"; break;
                    default:
                        if (v.n >= 16 && v.u16(0) == 0x8000 && v.u16(2) && 8 + 48 * size_t(v.u16(2)) <= v.n) p.kind = "object list";
                        else if (v.n >= 16 && v.u16(0) >= 256 && v.u16(0) <= 1024 && v.u8(6) >= 8 && v.u8(6) <= 48 && v.u32(12) == 12 + 4 * size_t(v.u32(8))) p.kind = "text";
                        else if (part.type / 1000 == 33) p.kind = "particle settings";
                        else if (part.type == 305) p.kind = "light settings";
                        else p.kind = "other data";
                    }
            }
        } catch (const Bad&) { p.kind = "damaged part"; }
        a.pieces.push_back(std::move(p));
    }
    return a;
}

const char* why_raw(const std::string& kind) {
    if (kind == "screen layout") return "positions of menu pictures; the format is not worked out yet (its pictures are converted)";
    if (kind == "particle settings") return "numbers for sparks and smoke; the format is not worked out yet";
    if (kind == "light settings") return "light and fog numbers; the format is not worked out yet";
    if (kind == "object settings") return "numbers one kind of object uses; the format is not worked out yet";
    if (kind == "rails") return "same family as the rails, but laid out differently; not worked out yet";
    if (kind == "unknown model data") return "a kind of model data this app doesn't know";
    if (kind == "damaged part") return "this part can't be read (damaged?)";
    return "the format is not worked out yet";
}

// Which texture set belongs to a model: by the names it asks for, nearest first; without names, the next set.
int textures_for(const Archive& a, size_t model) {
    const Piece& m = a.pieces[model];
    auto has_all = [&](const Piece& t) {
        for (auto& w : m.wants) if (std::none_of(t.textures.begin(), t.textures.end(), [&](auto& r) { return lower(r.name) == w; })) return false;
        return true;
    };
    int any = -1;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t d = 1; d < a.pieces.size(); ++d)
            for (int dir : {1, -1}) {
                long long i = (long long)model + dir * (long long)d;
                if (i < 0 || i >= (long long)a.pieces.size()) continue;
                const Piece& t = a.pieces[size_t(i)];
                if (t.kind != "textures" || (!pass && t.part.group != m.part.group)) continue;
                if (m.wants.empty() ? dir > 0 : has_all(t)) return int(i);
                if (any < 0 && dir > 0) any = int(i);
            }
    return m.wants.empty() ? any : -1;
}

struct Context;
struct Item {
    Category cat;
    Hash key;
    std::string output;           // relative path
    std::vector<size_t> rows;     // rows of its file that this item answers for
    uint64_t cost = 0, guess = 0; // work, expected output bytes
    std::function<Buffer(Context&)> make;             // the file's bytes ...
    std::function<std::string(Context&, const std::string&)> write;  // ... or writes itself and returns a note
    std::string note;
};
struct Plan { std::vector<Row> rows; std::vector<Item> items; uint64_t cost = 0; };

struct Context {
    Disc& disc;
    Output& out;
    Progress& progress;
    const Options& options;
    const Archive* a = nullptr;
    const Buffer* raw = nullptr;
    std::string note;
    void check() const { if (progress.cancel) throw Cancelled(); }
    Archive open(const std::string& name) { const DiscFile* f = disc.find(name); if (!f) throw Bad(name + " is not on this disc"); return take_apart(f, disc.get(*f)); }
};

// ------------------------------------------------------------------ models
Scene::Entry load_entry(const Archive& a, size_t model, int set, bool animate) {
    const Piece& p = a.pieces[model];
    Scene::Entry e;
    e.model = read_model(a.view(p));
    if (e.model.name.empty()) e.model.name = fmt("part %u-%u", p.part.type, p.part.slot);
    if (set >= 0) {
        const Piece& t = a.pieces[size_t(set)];
        View v = a.view(t);
        size_t n = e.model.textures.empty() ? t.textures.size() : e.model.textures.size();
        std::set<int> used;
        for (auto& x : e.model.meshes) for (auto& s : e.model.materials[size_t(x.material)].stages) used.insert(s.texture);
        for (size_t i = 0; i < n; ++i) {
            const TextureRef* r = i < t.textures.size() ? &t.textures[i] : nullptr;
            if (!e.model.textures.empty() && !(r && lower(r->name) == lower(e.model.textures[i])))
                for (auto& q : t.textures) if (lower(q.name) == lower(e.model.textures[i])) { r = &q; break; }
            Picture pic;
            if (r && r->size && used.count(int(i))) { try { pic = decode_texture(v.sub(r->offset, r->size)); } catch (const Bad& b) { e.model.notes.push_back("texture " + r->name + ": " + b.what()); } }
            e.pictures.push_back(std::move(pic));
            e.picture_names.push_back(r ? r->name : "");
        }
    }
    if (animate)
        for (size_t i = model + 1; i < a.pieces.size() && a.pieces[i].part.group == p.part.group && a.pieces[i].kind != "model"; ++i)
            if (a.pieces[i].kind == "animation" && a.pieces[i].max_id < p.nodes) {
                Motion m;
                try { m = read_motion(a.view(a.pieces[i]), "NGMO"); }
                catch (const Bad& b) { e.model.notes.push_back(std::string("one animation: ") + b.what()); continue; }
                if (m.name.empty()) m.name = fmt("Animation %u-%u", a.pieces[i].part.type, a.pieces[i].part.slot);
                e.motions.push_back(std::move(m));
            }
    return e;
}
std::string notes_of(const Scene& s) {
    std::set<std::string> all(s.notes.begin(), s.notes.end());
    for (auto& e : s.entries) all.insert(e.model.notes.begin(), e.model.notes.end());
    std::string o;
    for (auto& n : all) { if (o.size() > 300) { o += " ..."; break; } o += (o.empty() ? "" : "; ") + n; }
    return o;
}
std::vector<size_t> animations_of(const Archive& a, size_t model) {
    std::vector<size_t> out;
    for (size_t i = model + 1; i < a.pieces.size() && a.pieces[i].part.group == a.pieces[model].part.group && a.pieces[i].kind != "model"; ++i)
        if (a.pieces[i].kind == "animation" && a.pieces[i].max_id < a.pieces[model].nodes) out.push_back(i);
    return out;
}
// the ground, walls and scenery of a track, already in place (other models are objects that get placed)
bool is_track(const Piece& p) { return p.kind == "model" && ((p.part.type >= 160 && p.part.type < 170) || (p.part.type >= 100 && p.part.type < 110)); }

// ------------------------------------------------------------------ story scenes: S1F holds the actors, S1S1F, S1S2F ... their moves
struct Scenes { std::string cast; std::vector<std::string> shots; };
bool scene_file(const std::string& s, std::string& scene, bool& shot, char& kind) {  // S<n>F / S<n>S<k>F, also ...J
    if (s.size() < 3 || s[0] != 'S' || (s.back() != 'F' && s.back() != 'J')) return false;
    kind = s.back();
    std::string b = s.substr(1, s.size() - 2);
    size_t at = b.find('S');
    shot = at != std::string::npos;
    scene = b.substr(0, at);
    return number(scene) && (!shot || number(b.substr(at + 1)));
}
int actor_for(const Archive& cast, const std::string& motion, int max_id) {  // f1_cut02_snc -> snc
    std::string m = lower(without_ext(motion));
    int best = -1;
    size_t len = 0;
    for (size_t i = 0; i < cast.pieces.size(); ++i) {
        const Piece& p = cast.pieces[i];
        if (p.kind != "model" || p.name.empty() || max_id >= p.nodes) continue;
        std::string n = lower(without_ext(p.name));
        if (n.size() > len && (m == n || m.ends_with("_" + n))) { best = int(i); len = n.size(); }
    }
    return best;
}

// ------------------------------------------------------------------ the plan for one file
struct Planner {
    Disc& disc;
    const Options& options;
    Buffer rel;
    std::map<std::string, std::vector<std::string>> shots;  // "S1F" -> its shot files
    std::set<std::string> names;

    explicit Planner(Disc& d, const Options& o) : disc(d), options(o) {
        for (auto& f : disc.files) {
            names.insert(f.path);
            std::string s, st = stem_of(f.path);
            bool shot; char k;
            if (f.path == st && scene_file(st, s, shot, k) && shot) shots["S" + s + k].push_back(st);
        }
        if (auto* r = disc.find("_Main.rel")) { try { rel = disc.get(*r); } catch (const Bad&) {} }
    }

    struct Area { std::string folder, label; };
    Area area(const std::string& stem) const {
        auto track = [](int n) { return n >= 0 && n <= 16 ? fmt("%02d ", n) + kTracks[n] : fmt("%02d Battle stage", n); };
        std::string s = stem, tail;
        if (isdigit((unsigned char)s[0])) {
            while (!s.empty() && !isdigit((unsigned char)s.back())) { tail = s.back() + tail; s.pop_back(); }
            if (number(s) && (tail.empty() || tail == "M" || tail == "V" || tail.size() == 2)) {
                std::string t = track(std::stoi(s)), plain = t.substr(3);
                if (tail == "M") return {"Tracks/" + t + "/Three and four players", plain + " (3-4 players)"};
                if (tail == "V") return {"Tracks/" + t + "/Two players", plain + " (2 players)"};
                return {"Tracks/" + t, plain};
            }
        }
        if (stem.starts_with("TG") && number(stem.substr(2))) return {"Tracks/" + track(std::stoi(stem.substr(2))) + "/Tag Mode", "Tag Mode"};
        if (stem.starts_with("SVR") && number(stem.substr(3))) return {"Tracks/" + track(std::stoi(stem.substr(3))) + "/Survival", "Survival"};
        if (stem[0] == 'M' && number(stem.substr(1))) return {"Tracks/" + track(std::stoi(stem.substr(1))) + "/Mission Mode", track(std::stoi(stem.substr(1))).substr(3) + " (missions)"};
        if (stem.starts_with("SV")) return {"Tracks/Survival (" + stem + ")", stem};
        std::string sc; bool shot; char k;
        if (scene_file(stem, sc, shot, k)) return {std::string("Story scenes/Scene ") + (sc.size() < 2 ? "0" : "") + sc + (k == 'J' ? " (Japanese version)" : ""), "Scene " + sc};
        if (stem[0] == 'P' && stem.size() >= 3) {
            char l = stem[1];
            std::string r = stem.substr(2);
            if (l == 'B' && r.size() > 1 && racer_name(r[0]) && number(r.substr(1))) return {std::string("Racers/") + racer_name(r[0]) + "/" + stem, stem};
            if (const char* n = racer_name(l)) {
                bool light = r.size() > 2 && r.back() == 'M';
                if (light) r.pop_back();
                if (number(r)) {
                    int gear = gear_of_model(rel, unsigned(std::stoi(r)));
                    std::string g = gear >= 0 ? std::string(" on ") + kGears[gear] : " " + r;
                    return {std::string("Racers/") + n + (light ? "/Simpler models (rivals and split screen)" : ""), n + g};
                }
                return {std::string("Racers/") + n + "/Moves " + stem, stem};
            }
        }
        if (stem == "MO" || stem == "MB" || stem == "MS" || stem == "ME") return {"Racers/Shared moves " + stem, stem};
        return {"Menus and other/" + clean_name(stem), stem};
    }

    Row& row(Plan& p, const Archive& a, const Piece& x) {
        Row r;
        r.source = a.file->path; r.part = a.id(x); r.type = x.kind; r.offset = x.part.offset; r.size = x.part.size;
        p.rows.push_back(r);
        return p.rows.back();
    }
    bool on(Category c) const { return options.categories >> c & 1; }
    void add(Plan& p, Item i) { p.cost += i.cost; p.items.push_back(std::move(i)); }

    // the shared list of file names a racer's animation set uses: model file, shared moves
    std::pair<std::string, std::string> racer_set(const std::string& stem) const {
        if (stem.size() != 3 || stem[0] != 'P' || !racer_name(stem[1])) return {};
        char k = stem[2];
        int lo, hi;
        if (k == 'O') lo = 0, hi = 39; else if (k == 'B') lo = 40, hi = 69; else if (k == 'S') lo = 70, hi = 99; else if (k == 'P') lo = 22, hi = 22; else if (k == 'E') lo = 0, hi = 99; else return {};
        std::string shared = std::string("M") + k;
        if (!names.count(shared)) shared.clear();
        for (int g = lo; g <= hi; ++g) { std::string m = fmt("P%c%02d", stem[1], g); if (names.count(m)) return {m, shared}; }
        if (k == 'B' || k == 'S' || k == 'P') for (int g = 0; g <= 99; ++g) { std::string m = fmt("P%c%02d", stem[1], g); if (names.count(m)) return {m, shared}; }
        return {};
    }

    void archive(Plan& p, const Archive& a) {
        Area ar = area(a.stem);
        const size_t first = p.rows.size();
        for (auto& x : a.pieces) row(p, a, x);
        auto row_of = [&](size_t i) { return first + i; };
        std::string sc; bool shot = false; char kind = 0;
        bool scene = scene_file(a.stem, sc, shot, kind);
        std::string cast_name = scene ? "S" + sc + kind : "";
        auto moves = racer_set(a.stem);
        std::vector<bool> handled(a.pieces.size());

        // raw pieces
        if (on(kParts))
            for (size_t i = 0; i < a.pieces.size(); ++i) {
                const Piece& x = a.pieces[i];
                if (!x.part.size) continue;
                Item it{kParts, Hash().add(a.view(x)), "Unpacked parts/" + clean_name(a.stem) + "/" + fmt("%03u_%u_%02u", x.part.group, x.part.type, x.part.slot) + (x.name.empty() ? "" : " " + without_ext(x.name)) + "." + part_ext(x), {row_of(i)}, x.part.size / 8, x.part.size, {}, {}, {}};
                size_t o = x.part.offset, n = x.part.size;
                it.make = [o, n](Context& c) { View v = View(c.a->data).sub(o, n); return Buffer(v.p, v.p + v.n); };
                add(p, std::move(it));
            }

        // pictures
        std::map<std::string, int> used;
        for (size_t i = 0; i < a.pieces.size(); ++i) {
            const Piece& x = a.pieces[i];
            if (x.kind != "textures") continue;
            handled[i] = true;
            View v = a.view(x);
            if (!on(kPictures)) { p.rows[row_of(i)].status = kNotChosen; continue; }
            p.rows[row_of(i)].status = kConverted;
            p.rows[row_of(i)].note = fmt("%zu pictures, listed below", x.textures.size());
            for (size_t k = 0; k < x.textures.size(); ++k) {
                const TextureRef& t = x.textures[k];
                Row r;
                r.source = a.file->path; r.part = a.id(x) + " picture " + std::to_string(k) + " " + clean_name(t.name); r.offset = x.part.offset + t.offset; r.size = t.size;
                r.type = t.size ? fmt("picture %ux%u %s", t.w, t.h, texture_format_name(t.format)) : "picture";
                if (!t.size) { r.status = kEmpty; r.note = "an empty place in the list"; p.rows.push_back(r); continue; }
                p.rows.push_back(r);
                std::string base = clean_name(t.name);
                int again = used[lower(base)]++;
                if (again) base += fmt(" (%d)", again + 1);
                Item it{kPictures, Hash().add(v.sub(t.offset, t.size)).add(1), ar.folder + "/Pictures/" + base + ".png", {p.rows.size() - 1}, uint64_t(t.w) * t.h * 4 + 2000, uint64_t(t.w) * t.h * 2, {}, {}, {}};
                size_t o = x.part.offset + t.offset, n = t.size;
                it.make = [o, n](Context& c) { return png(decode_texture(View(c.a->data).sub(o, n))); };
                add(p, std::move(it));
            }
        }

        // the track itself: all its pieces in one scene, with the sky
        std::vector<size_t> track, sky;
        for (size_t i = 0; i < a.pieces.size(); ++i) { if (is_track(a.pieces[i])) track.push_back(i); else if (a.pieces[i].kind == "model" && a.pieces[i].part.type / 10 == 13) sky.push_back(i); }
        std::vector<size_t> objects;
        for (size_t i = 0; i < a.pieces.size(); ++i) if (a.pieces[i].kind == "object list") objects.push_back(i);
        if (!track.empty()) {
            std::vector<size_t> rows;
            Hash h, ho;
            uint64_t size = 0;
            for (auto* set : {&track, &sky}) for (size_t i : *set) {
                rows.push_back(row_of(i)); handled[i] = true;
                h.add(a.view(a.pieces[i])); size += a.pieces[i].part.size;
                int t = textures_for(a, i);
                if (t >= 0) h.add(a.view(a.pieces[size_t(t)]));
            }
            for (size_t r : rows) p.rows[r].status = on(kModels) ? kConverted : kNotChosen;
            if (on(kModels)) {
                Item it{kModels, h.add(2), ar.folder + "/" + ar.label + ".glb", rows, size * 6, size * 4, {}, {}, {}};
                auto parts = track;
                parts.insert(parts.end(), sky.begin(), sky.end());
                it.make = [parts](Context& c) {
                    Scene s;
                    for (size_t i : parts) { c.check(); s.entries.push_back(load_entry(*c.a, i, textures_for(*c.a, i), false)); }
                    Buffer b = s.glb(false);
                    c.note = notes_of(s);
                    return b;
                };
                add(p, it);
                if (!objects.empty()) {
                    ho = h;
                    std::vector<size_t> object_rows;
                    for (size_t i : objects) object_rows.push_back(row_of(i));
                    for (auto& x : a.pieces) if (x.part.size) ho.add(a.view(x));
                    Item w{kModels, ho.add(3), ar.folder + "/" + ar.label + " with objects.glb", object_rows, size * 8, size * 5, {}, {}, {}};
                    w.make = [parts, objects](Context& c) {
                        Scene s;
                        for (size_t i : parts) { c.check(); s.entries.push_back(load_entry(*c.a, i, textures_for(*c.a, i), false)); }
                        std::map<unsigned, std::vector<Scene::Place>> where;
                        for (size_t i : objects) {
                            View v = c.a->view(c.a->pieces[i]);
                            for (unsigned k = 0; k < v.u16(2); ++k) {
                                size_t e = 8 + 48 * size_t(k);
                                Scene::Place at;
                                for (size_t q = 0; q < 3; ++q) { at.at[q] = v.f32(e + 12 + 4 * q); at.turn[q] = v.f32(e + 24 + 4 * q); at.size[q] = v.f32(e + 36 + 4 * q); if (!(at.size[q] > 0 && at.size[q] < 100)) at.size[q] = 1; if (!std::isfinite(at.at[q] + at.turn[q])) at.at[q] = at.turn[q] = 0; }
                                where[v.u16(e)].push_back(at);
                            }
                        }
                        for (size_t i = 0; i < c.a->pieces.size(); ++i) {
                            const Piece& x = c.a->pieces[i];
                            auto at = where.find(x.part.type);
                            if (x.kind != "model" || at == where.end()) continue;
                            c.check();
                            try {
                                auto e = load_entry(*c.a, i, textures_for(*c.a, i), false);
                                e.places = at->second;
                                s.entries.push_back(std::move(e));
                            } catch (const Bad&) {}
                            where.erase(at);  // the first model is the object's normal look
                        }
                        return s.glb(false);
                    };
                    add(p, std::move(w));
                }
            }
        }

        // every other model, with the animations that follow it
        std::map<std::string, int> model_names;
        for (size_t i = 0; i < a.pieces.size(); ++i) {
            const Piece& x = a.pieces[i];
            if (x.kind != "model") continue;
            auto anim = animations_of(a, i);
            if (is_track(x) && anim.empty()) continue;
            std::vector<size_t> rows, faces;
            if (!is_track(x)) rows.push_back(row_of(i));
            for (size_t k : anim) { rows.push_back(row_of(k)); handled[k] = true; }
            int shapes = -1;
            for (size_t k = i + 1; k < a.pieces.size() && a.pieces[k].part.group == x.part.group && a.pieces[k].kind != "model"; ++k)
                if (a.pieces[k].kind == "face shapes") { shapes = int(k); rows.push_back(row_of(k)); handled[k] = true; }
            handled[i] = true;
            bool want = on(kModels) || (on(kAnimations) && !anim.empty());
            for (size_t r : rows) p.rows[r].status = want ? kConverted : kNotChosen;
            if (!want) continue;
            int set = textures_for(a, i);
            Hash h = Hash().add(a.view(x));
            uint64_t size = x.part.size;
            if (set >= 0) { h.add(a.view(a.pieces[size_t(set)])); size += a.pieces[size_t(set)].part.size; }
            for (size_t k : anim) { h.add(a.view(a.pieces[k])); size += a.pieces[k].part.size; }
            std::vector<std::string> scene_shots;
            if (scene && !shot && on(kAnimations)) { auto s = shots.find(a.stem); if (s != shots.end()) scene_shots = s->second; }
            if (shapes >= 0) { h.add(a.view(a.pieces[size_t(shapes)])); size += a.pieces[size_t(shapes)].part.size; }
            for (auto& s : scene_shots) if (auto* f = disc.find(s)) h.add(shot_hash(*f));
            std::string base = x.name.empty() ? fmt("part %u-%u", x.part.type, x.part.slot) : without_ext(x.name);
            bool racer = x.part.type == 0 && a.stem[0] == 'P' && a.stem.size() >= 4 && x.part.slot == 0;
            if (racer) base = ar.label;
            int again = model_names[lower(base)]++;
            if (again) base += fmt(" (%d)", again + 1);
            std::string folder = ar.folder + (racer || scene ? "" : a.stem[0] == 'P' ? "/Attack effects" : x.part.type / 1000 == 31 ? "/Effects" : is_track(x) ? "/Moving parts" : "/Objects");
            Item it{on(kModels) ? kModels : kAnimations, h.add(4), folder + "/" + base + ".glb", rows, size * 5 + (scene_shots.empty() ? 0 : 20000000), size * 3 + (scene_shots.empty() ? 0 : 3000000), {}, {}, {}};
            bool clips = on(kAnimations);
            it.make = [i, set, shapes, scene_shots, clips](Context& c) {
                Scene s;
                s.entries.push_back(load_entry(*c.a, i, set, clips));
                auto& e = s.entries[0];
                if (shapes >= 0) { try { read_shapes(c.a->view(c.a->pieces[size_t(shapes)]), e.model); } catch (const Bad& b) { e.model.shapes.clear(); s.notes.push_back(b.what()); } }
                for (auto& name : scene_shots) {
                    c.check();
                    Archive m = c.open(name);
                    for (auto& q : m.pieces) {
                        if (q.kind != "animation" && q.kind != "face animation") continue;
                        bool face = q.kind == "face animation";
                        if (actor_for(*c.a, q.name, q.max_id) != int(i)) continue;
                        try { (face ? e.shape_motions : e.motions).push_back(read_motion(m.view(q), face ? "NGMM" : "NGMO")); }
                        catch (const Bad& b) { s.notes.push_back(q.name + ": " + b.what()); }
                    }
                }
                Buffer b = s.glb(clips);
                c.note = notes_of(s);
                return b;
            };
            add(p, std::move(it));
        }

        // a racer's own moves: put on the racer, together with the moves all racers share
        if (!moves.first.empty()) {
            std::vector<size_t> own;
            for (size_t i = 0; i < a.pieces.size() && a.pieces[i].kind != "model"; ++i) if (a.pieces[i].kind == "animation") own.push_back(i);
            if (!own.empty() || !moves.second.empty()) {  // Eggman has only the set made for him (ME)
                std::vector<size_t> rows;
                Hash h;
                uint64_t size = 1000000;
                for (size_t k : own) { rows.push_back(row_of(k)); handled[k] = true; p.rows[row_of(k)].status = on(kAnimations) ? kConverted : kNotChosen; h.add(a.view(a.pieces[k])); size += a.pieces[k].part.size; }
                if (on(kAnimations)) {
                    char k = a.stem[2];
                    const char* what = k == 'O' ? "board" : k == 'B' ? "bike" : k == 'S' ? "skates" : k == 'P' ? "Opa Opa" : "own machine";
                    h.add(uint64_t(a.stem[1])).add(uint64_t(k)).add(5);
                    Item it{kAnimations, h, std::string("Racers/") + racer_name(a.stem[1]) + "/Animations - " + what + ".glb", rows, size * 8 + 30000000, size * 4 + 8000000, {}, {}, {}};
                    auto files = moves;
                    it.make = [own, files](Context& c) {
                        Archive model = c.open(files.first);
                        size_t i = 0;
                        while (i < model.pieces.size() && model.pieces[i].kind != "model") ++i;
                        if (i == model.pieces.size()) throw Bad("the racer's model can't be read");
                        Scene s;
                        s.entries.push_back(load_entry(model, i, textures_for(model, i), false));
                        auto& e = s.entries[0];
                        unsigned left = 0;
                        auto take = [&](const Archive& from, size_t k, const char* prefix) {
                            const Piece& q = from.pieces[k];
                            if (q.max_id >= int(e.model.bones.size())) { ++left; return; }
                            Motion m;
                            try { m = read_motion(from.view(q), "NGMO"); }
                            catch (const Bad& b) { s.notes.push_back(fmt("%s %02u: ", prefix, q.part.slot) + b.what()); return; }
                            m.name = fmt("%s %02u", prefix, q.part.slot) + (m.name.empty() ? "" : " " + m.name);
                            e.motions.push_back(std::move(m));
                        };
                        for (size_t k : own) take(*c.a, k, "Own");
                        c.check();
                        if (!files.second.empty()) {
                            Archive shared = c.open(files.second);
                            for (size_t k = 0; k < shared.pieces.size(); ++k) if (shared.pieces[k].kind == "animation") take(shared, k, "Shared");
                        }
                        c.check();
                        if (left) s.notes.push_back(fmt("%u animations are for another skeleton", left));
                        Buffer b = s.glb();
                        c.note = notes_of(s);
                        return b;
                    };
                    add(p, std::move(it));
                }
            }
        }

        // story scene shots: their moves are inside the actors' files
        Archive cast;
        if (scene && shot)
            if (auto* f = disc.find(cast_name)) { try { cast = take_apart(f, disc.get(*f)); } catch (const Bad&) {} }
        const bool shared_moves = a.stem == "MO" || a.stem == "MB" || a.stem == "MS" || a.stem == "ME";

        std::map<std::string, int> data_names;
        for (size_t i = 0; i < a.pieces.size(); ++i) {
            const Piece& x = a.pieces[i];
            Row& r = p.rows[row_of(i)];
            if (x.kind == "empty") { r.status = kEmpty; r.note = "an empty place in the file"; continue; }
            if (handled[i]) continue;
            size_t o = x.part.offset, n = x.part.size;
            std::string base = x.name.empty() ? fmt("%s %u-%u", x.kind.c_str(), x.part.type, x.part.slot) : without_ext(x.name);
            if (int again = data_names[lower(base + x.kind)]++) base += fmt(" (%d)", again + 1);
            auto simple = [&](Category cat, const std::string& path, uint64_t cost, uint64_t guess, std::function<Buffer(Context&)> make) {
                r.status = on(cat) ? kConverted : kNotChosen;
                if (on(cat)) add(p, Item{cat, Hash().add(a.view(x)).add(6 + uint64_t(cat)), path, {row_of(i)}, cost, guess, std::move(make), {}, {}});
            };
            auto text = [](std::string s) { return Buffer(s.begin(), s.end()); };
            if (x.kind == "animation" || x.kind == "face animation" || x.kind == "surface animation" || x.kind == "camera" || x.kind == "face shapes") {
                if (shared_moves && x.kind == "animation") {
                    r.status = on(kAnimations) ? kConverted : kNotChosen;
                    r.output = !on(kAnimations) ? "" : a.stem == "ME" ? "Racers/Eggman/Animations - own machine.glb" : a.stem == "MO" ? "Racers/<racer>/Animations - board.glb" : a.stem == "MB" ? "Racers/<racer>/Animations - bike.glb" : "Racers/<racer>/Animations - skates.glb";
                    r.note = a.stem == "ME" ? "a move of Eggman's" : "a move the racers share; it is in each racer's animation file";
                    continue;
                }
                if (!cast.pieces.empty() && (x.kind == "animation" || x.kind == "face animation")) {
                    int act = actor_for(cast, x.name, x.max_id);
                    if (act >= 0) {
                        r.status = on(kAnimations) ? kConverted : kNotChosen;
                        r.output = on(kAnimations) ? ar.folder + "/" + without_ext(cast.pieces[size_t(act)].name) + ".glb" : "";
                        r.note = "inside the model of the one who moves";
                        r.in_actor = true;
                        continue;
                    }
                }
                if (x.kind == "face shapes") { r.note = "its model could not be found"; continue; }
                simple(kAnimations, ar.folder + "/Animation numbers/" + base + (x.kind == "surface animation" ? " (surface)" : x.kind == "face animation" ? " (face)" : x.kind == "camera" ? " (camera)" : "") + ".json", n * 4, n * 3,
                       [o, n, text](Context& c) { return text(motion_json(View(c.a->data).sub(o, n))); });
            } else if (x.kind == "object list")
                simple(kData, ar.folder + "/Lists/" + base + ".csv", n, n * 2, [o, n, text](Context& c) { return text(objects_csv(View(c.a->data).sub(o, n))); });
            else if (x.kind == "path")
                simple(kData, ar.folder + "/Lists/" + base + ".csv", n, n, [o, n, text](Context& c) { return text(path_csv(View(c.a->data).sub(o, n))); });
            else if (x.kind == "rails") {
                bool good = true;
                try { rails_csv(a.view(x)); } catch (const Bad&) { good = false; }
                if (good) simple(kData, ar.folder + "/Lists/" + base + ".csv", n, n, [o, n, text](Context& c) { return text(rails_csv(View(c.a->data).sub(o, n))); });
                else r.note = why_raw("rails");
            } else if (x.kind == "collision")
                simple(kData, ar.folder + "/Collision/" + base + ".glb", n * 2, n, [o, n](Context& c) { return collision_glb(View(c.a->data).sub(o, n)); });
            else if (x.kind == "text") text_items(p, a, i, row_of(i), ar.folder, base);
            else r.note = why_raw(x.kind);
        }
    }

    void text_items(Plan& p, const Archive& a, size_t i, size_t row, const std::string& folder, const std::string& base) {
        const Piece& x = a.pieces[i];
        int sheet = -1;
        for (size_t k = i + 1; k < a.pieces.size(); ++k) if (a.pieces[k].kind == "textures") { sheet = int(k); break; }
        Row& r = p.rows[row];
        TextTable t;
        try {
            if (sheet < 0) throw Bad("its letters can't be found");
            t = text_table(a.view(x), a.pieces[size_t(sheet)].textures[0].w);
        } catch (const Bad& b) { r.note = b.what(); return; }
        r.type = fmt("text (%zu texts)", t.lines.size());
        r.status = on(kPictures) ? kConverted : kNotChosen;
        if (!on(kPictures)) return;
        const size_t page = 60, pages = (t.lines.size() + page - 1) / page;
        Hash h = Hash().add(a.view(x)).add(a.view(a.pieces[size_t(sheet)]));
        for (size_t q = 0; q < pages; ++q) {
            Item it{kPictures, Hash(h).add(100 + q), folder + "/Texts/" + base + (pages > 1 ? fmt(" page %02zu", q + 1) : "") + ".png", {row}, 3000000, 150000, {}, {}, {}};
            it.make = [i, sheet, q](Context& c) {
                const Piece &x = c.a->pieces[i], &s = c.a->pieces[size_t(sheet)];
                View v = c.a->view(s);
                TextTable t = text_table(c.a->view(x), s.textures[0].w);
                return png(draw_text(t, decode_texture(v.sub(s.textures[0].offset, s.textures[0].size)), q * page, page));
            };
            add(p, std::move(it));
        }
        Item it{kPictures, Hash(h).add(99), folder + "/Texts/" + base + ".json", {row}, x.part.size * 4, x.part.size * 3, {}, {}, {}};
        it.make = [i, sheet](Context& c) {
            std::string s = text_json(text_table(c.a->view(c.a->pieces[i]), c.a->pieces[size_t(sheet)].textures[0].w));
            return Buffer(s.begin(), s.end());
        };
        add(p, std::move(it));
    }

    std::mutex hash_lock;
    std::map<std::string, Hash> hashes;
    Hash shot_hash(const DiscFile& f) {
        { std::lock_guard l(hash_lock); auto i = hashes.find(f.path); if (i != hashes.end()) return i->second; }
        Hash h;
        try { h.add(disc.get(f)); } catch (const Bad&) {}
        std::lock_guard l(hash_lock);
        return hashes[f.path] = h;
    }

    Plan plan(const DiscFile& f) {
        Plan p;
        Row whole;
        whole.source = f.path; whole.offset = f.offset; whole.size = f.size; whole.type = "file";
        p.rows.push_back(whole);
        std::string ext = lower(f.path.substr(f.path.rfind('.') == std::string::npos ? f.path.size() : f.path.rfind('.') + 1)), stem = stem_of(f.path);
        auto head = [&](size_t n) { Buffer b(std::min<size_t>(n, f.size)); if (!b.empty()) disc.read(f.offset, b.data(), b.size()); return b; };
        if (on(kDiscFiles)) {
            Item it{kDiscFiles, Hash().add(f.offset).add(Hash().add(View(reinterpret_cast<const uint8_t*>(f.path.data()), f.path.size())).a), (f.path.starts_with("sys/") ? "Disc files/System/" + f.path.substr(4) : "Disc files/" + f.path), {}, f.size / 4 + 100, f.size, {}, {}, {}};
            it.write = [&f](Context& c, const std::string& path) {
                Output::File o(c.out, path);
                Buffer b(std::min<size_t>(f.size, 4 << 20));
                for (uint64_t at = 0; at < f.size;) {
                    c.check();
                    size_t k = size_t(std::min<uint64_t>(b.size(), f.size - at));
                    c.disc.read(f.offset + at, b.data(), k);
                    o.write(b.data(), k);
                    at += k;
                }
                o.done();
                return std::string();
            };
            add(p, std::move(it));
        }
        try {
            Row& r = p.rows[0];
            Buffer h = head(64);
            View v(h);
            auto single = [&](Category cat, const std::string& type, const std::string& path, uint64_t cost, uint64_t guess, std::function<Buffer(Context&)> make) {
                r.type = type;
                r.status = on(cat) ? kConverted : kNotChosen;
                if (on(cat)) add(p, Item{cat, Hash().add(f.offset).add(uint64_t(cat)).add(cost), path, {0}, cost, guess, std::move(make), {}, {}});
            };
            auto more = [&](Category cat, const std::string& path, std::function<Buffer(Context&)> make) {
                if (on(cat)) add(p, Item{cat, Hash().add(f.offset).add(uint64_t(cat)).add(Hash().add(View(reinterpret_cast<const uint8_t*>(path.data()), path.size())).a), path, {0}, f.size, f.size / 20, std::move(make), {}, {}});
            };
            auto text = [](std::string s) { if (s.empty()) throw Bad("the table was not found in this version of the game"); return Buffer(s.begin(), s.end()); };
            if (!f.size) { r.status = kEmpty; r.note = "an empty file"; return p; }
            if (f.path.starts_with("sys/")) {
                r.type = "system area";
                r.note = "the console's own data, kept as it is";
                if (f.path == "sys/main.dol") {
                    r.type = "game program"; r.note = "program code; the readable words in it are in Data";
                    more(kData, "Data/Words in the program (main.dol).txt", [text](Context& c) { return text(program_strings(*c.raw)); });
                }
            } else if (ext == "rel") {
                r.type = "game program"; r.note = "program code; its tables and readable words are in Data";
                if (stem == "_Main") {
                    more(kData, "Data/Extreme Gear.csv", [text](Context& c) { return text(gears_csv(*c.raw)); });
                    more(kData, "Data/Racers.csv", [text](Context& c) { return text(characters_csv(*c.raw)); });
                }
                more(kData, "Data/Words in the program (" + clean_name(stem) + ").txt", [text](Context& c) { return text(program_strings(*c.raw)); });
            } else if (v.n >= 6 && v.u8(0) == 0x80 && ext == "adx") {
                const char* n = look_up(kSongs, stem);
                bool scene_sound = stem.size() == 4 && stem[0] == 'E' && stem[3] == 'E' && number(stem.substr(1, 2));
                std::string name = clean_name(stem) + (n ? std::string(" ") + n : scene_sound ? " Story scene " + stem.substr(1, 2) : "");
                single(kSounds, "music or long sound (ADX)", (scene_sound ? "Sound/Story scenes/" : "Sound/Music/") + name + ".wav", uint64_t(f.size) * 4, uint64_t(f.size) * 32 / 9, [](Context& c) { Sound s = decode_adx(*c.raw); c.note = s.note; return wav(s); });
            } else if (v.is(0, "AFS")) {
                Buffer all = disc.get(f);
                auto files = afs_files(all);
                if (files.empty()) throw Bad("the sound archive is damaged");
                r.type = "sound archive"; r.status = on(kSounds) ? kConverted : kNotChosen; r.note = fmt("%zu sounds, listed below", files.size());
                std::map<std::string, int> used;
                for (auto& s : files) {
                    Row q;
                    q.source = f.path; q.part = clean_name(s.name); q.type = "voice (ADX)"; q.offset = s.offset; q.size = s.size;
                    q.status = s.size ? on(kSounds) ? kConverted : kNotChosen : kEmpty;
                    p.rows.push_back(q);
                    if (!s.size || !on(kSounds)) continue;
                    std::string base = clean_name(without_ext(s.name));
                    if (int again = used[lower(base)]++) base += fmt(" (%d)", again + 1);
                    if (s.offset > all.size() || s.size > all.size() - s.offset) { p.rows.back().status = kFailed; p.rows.back().note = "it lies outside the archive (damaged?)"; continue; }
                    Item it{kSounds, Hash().add(View(all).sub(s.offset, s.size)).add(20), "Sound/Voices/" + clean_name(stem) + "/" + base + ".wav", {p.rows.size() - 1}, s.size * 4, s.size * 32 / 9, {}, {}, {}};
                    it.make = [s](Context& c) { Sound w = decode_adx(View(*c.raw).sub(s.offset, s.size)); c.note = w.note; return wav(w); };
                    add(p, std::move(it));
                }
            } else if (v.is(0, "gcaxDTPK")) {
                Buffer all = disc.get(f);
                auto bank = bank_samples(all);
                if (bank.empty()) throw Bad("the sound bank is damaged");
                r.type = "sound bank"; r.status = on(kSounds) ? kConverted : kNotChosen; r.note = fmt("%zu sounds, listed below; when each one plays is not converted", bank.size());
                const char* who = look_up(kBanks, stem);
                std::string folder = who ? std::string("Sound/Voices/In races/") + who : "Sound/Sound effects/" + clean_name(stem);
                for (size_t i = 0; i < bank.size(); ++i) {
                    Row q;
                    q.source = f.path; q.part = fmt("sound %02zu", i); q.type = "sound effect"; q.offset = bank[i].offset; q.size = bank[i].size;
                    q.status = on(kSounds) ? kConverted : kNotChosen;
                    p.rows.push_back(q);
                    if (!on(kSounds)) continue;
                    Item it{kSounds, Hash().add(all).add(i), folder + "/" + clean_name(stem) + fmt(" %02zu", i) + ".wav", {p.rows.size() - 1}, bank[i].size * 4, bank[i].size * 7 / 2, {}, {}, {}};
                    it.make = [i](Context& c) { return wav(decode_dsp(*c.raw, bank_samples(*c.raw).at(i))); };
                    add(p, std::move(it));
                }
            } else if (v.n >= 4 && v.u32(0) == 0x1BA) {
                r.type = "movie";
                r.status = on(kMovies) ? kConverted : kNotChosen;
                if (on(kMovies)) {
                    Item it{kMovies, Hash().add(f.offset).add(30), "Movies/" + clean_name(stem) + ".mp4", {0}, uint64_t(f.size) * 6, uint64_t(f.size), {}, {}, {}};
                    it.write = [](Context& c, const std::string& path) {
                        MovieParts m = split_movie(*c.raw);
                        Sound s;
                        std::string note;
                        if (!m.audio.empty()) { try { s = decode_adx(m.audio); } catch (const Bad& b) { note = std::string("no sound: ") + b.what(); } }
                        else note = "this movie has no sound of its own";
                        fs::path p = c.out.place(path);
                        // Windows' movie writer doesn't take the long form of a path
                        fs::path plain = c.out.root / fs::path(path);
                        try { write_mp4(plain.make_preferred(), m.video, &s, [&] { return !c.progress.cancel; }); }
                        catch (...) { std::error_code e; fs::remove(p, e); throw; }
                        std::error_code e;
                        c.out.bytes += fs::file_size(p, e);
                        return note;
                    };
                    add(p, std::move(it));
                }
            } else if (v.is(0, "BNR1") || v.is(0, "BNR2")) {
                single(kPictures, "disc banner", "Data/Disc banner.png", 10000, 6000, [](Context& c) { return png(banner_picture(*c.raw)); });
                more(kData, "Data/Disc banner.json", [text](Context& c) { return text(banner_json(*c.raw)); });
            } else {
                Archive a = take_apart(&f, disc.get(f));
                if (a.pieces.empty()) {
                    r.type = "other file"; r.note = "a small helper file, kept as it is";
                    if (f.size > 4096) r.note = "the format is not worked out yet";
                    if (ext == "adx" || ext == "afs" || ext == "sfd") throw Bad("this sound or movie file can't be read (damaged?)");
                } else {
                    r.type = is_packed(View(h)) ? "packed archive" : "archive";
                    r.status = kConverted;
                    r.note = fmt("%zu parts, listed below", a.pieces.size());
                    archive(p, a);
                }
            }
        } catch (const Cancelled&) { throw; }
        catch (const std::bad_alloc&) { p.rows[0].status = kFailed; p.rows[0].note = "not enough memory"; }
        catch (const std::exception& e) { p.rows[0].status = kFailed; p.rows[0].note = e.what(); }
        return p;
    }
};

// ------------------------------------------------------------------ Riders Rebuilt's own additions
const char* const kExtraFolders[][2] = {{"characters", "Characters"}, {"gear", "Extreme Gear"}, {"running-shoes", "Running Gear"}, {"voices", "Voices"}, {"achievements", "Achievements"}};
const char* const kExtraFiles[] = {"boost-fx.rrfx", "shoes-boost.rrsnd", "shadow-air-shoes.rrjetfx", "super-boost-aura.glb", "super-shadow-card.rrpose"};

struct Extra { std::string from, to; fs::path path; uint64_t size; };
// the player's own folder wins over what came with the app
std::vector<Extra> find_extras(const Options& o) {
    std::map<std::string, Extra> all;
    for (const fs::path& root : {o.game_folder, o.extras}) {
        if (root.empty()) continue;
        std::error_code e;
        auto add = [&](const fs::path& p, const std::string& from, const std::string& to) { std::error_code x; auto n = fs::file_size(p, x); if (!x && n < (512u << 20)) all.try_emplace(lower(from), Extra{from, to, p, n}); };
        for (auto& f : kExtraFolders)
            for (auto it = fs::recursive_directory_iterator(root / f[0], fs::directory_options::skip_permission_denied, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
                std::error_code x;
                if (!it->is_regular_file(x)) continue;
                auto u8 = it->path().lexically_relative(root / f[0]).generic_u8string();
                std::string rel(u8.begin(), u8.end()), safe;
                if (it->path().filename().string().starts_with(".")) continue;
                for (size_t a = 0; a <= rel.size();) { size_t b = std::min(rel.find('/', a), rel.size()); safe += (safe.empty() ? "" : "/") + clean_name(rel.substr(a, b - a)); a = b + 1; }
                add(it->path(), std::string(f[0]) + "/" + rel, std::string(f[1]) + "/" + safe);
            }
        for (auto* n : kExtraFiles) { std::error_code x; if (fs::is_regular_file(root / n, x)) add(root / n, n, std::string("Effects/") + n); }
    }
    std::vector<Extra> out;
    for (auto& [k, v] : all) out.push_back(std::move(v));
    return out;
}

Buffer read_whole(const fs::path& p, uint64_t size) {
#ifdef _WIN32
    FILE* f = _wfopen(Output::native(p).c_str(), L"rb");
#else
    FILE* f = fopen(p.c_str(), "rb");
#endif
    if (!f) throw Bad("the file can't be opened");
    Buffer b(size);
    size_t n = fread(b.data(), 1, b.size(), f);
    fclose(f);
    if (n != b.size()) throw Bad("the file can't be read");
    return b;
}

void extract_extras(const Options& opt, Disc& disc, Output& out, Progress& pg, std::vector<Row>& rows) {
    auto racer = [&](std::initializer_list<const char*> names) {  // the disc's own racer, without the board
        for (auto* n : names)
            if (auto* f = disc.find(n)) {
                Archive a = take_apart(f, disc.get(*f));
                for (size_t i = 0; i < a.pieces.size(); ++i)
                    if (a.pieces[i].kind == "model") {
                        auto e = load_entry(a, i, textures_for(a, i), false);
                        std::erase_if(e.model.meshes, [](auto& m) { return m.node == 2; });
                        return e;
                    }
            }
        throw Bad("the racer these moves are for is not on this disc");
    };
    for (auto& x : find_extras(opt)) {
        if (pg.cancel) throw Cancelled();
        Row r;
        r.source = "Riders Rebuilt"; r.part = x.from; r.type = "Riders Rebuilt extra"; r.size = x.size;
        const std::string base = "Riders Rebuilt/", dir = base + x.to.substr(0, x.to.rfind('/') + 1), stem = stem_of(x.to), ext = lower(x.to.substr(x.to.rfind('.') == std::string::npos ? x.to.size() : x.to.rfind('.') + 1));
        pg.say(base + x.to);
        try {
            Buffer b = read_whole(x.path, x.size);
            View v(b);
            const bool ours = ext.starts_with("rr") || ext == "pack";
            std::vector<NamedFile> made;
            auto moves = [&](Scene::Entry e, std::vector<Motion> m, const std::string& name) {
                Scene s;
                e.motions = std::move(m);
                s.entries.push_back(std::move(e));
                made.push_back({name, s.glb()});
            };
            if (ours) {
                r.unpacked = dir + "Original files/" + stem + "." + ext;
                out.write(r.unpacked, v);
                try {
                    const bool shadow = lower(x.from).find("shadow") != std::string::npos;
                    if (ext == "rrskate") { auto e = racer({shadow ? "PD00" : "PS00"}); auto m = run_clips(v, e.model, shadow); moves(std::move(e), std::move(m), std::string(shadow ? "Shadow" : "Sonic") + " - running and skating.glb"); }
                    else if (ext == "rrdrift") { auto e = racer({"PS00"}); auto m = drift_clips(v, e.model); moves(std::move(e), std::move(m), "Sonic - drifting.glb"); }
                    else if (ext == "rrpose") { auto e = racer({"PD70", "PD72", "PD00"}); auto m = card_pose(v, e.model); moves(std::move(e), {m}, "Super Shadow - stance.glb"); }
                    else if (ext == "rrfx") made = boost_effect(v);
                    else if (ext == "rrsnd") made = boost_sounds(v);
                    else if (ext == "rrjetfx") made = jet_files(v);
                    else if (ext == "rrjets") { std::string s = jet_points(v); made.push_back({"Where the jets sit.csv", Buffer(s.begin(), s.end())}); }
                    else if (ext == "pack") {
                        DiscFile f{x.from, 0, uint32_t(x.size)};
                        Archive a = take_apart(&f, b);
                        for (size_t i = 0; i < a.pieces.size(); ++i)
                            if (a.pieces[i].kind == "model") {
                                std::string who = x.to.substr(x.to.find('/') + 1);
                                who = who.substr(0, who.find('/'));
                                Scene s;
                                s.entries.push_back(load_entry(a, i, textures_for(a, i), false));
                                made.push_back({(stem == "body" ? who : who + " " + stem) + (i ? fmt(" (%zu)", i) : "") + ".glb", s.glb()});
                                break;
                            }
                    }
                    if (made.empty()) throw Bad("numbers only this game uses");
                    for (auto& m : made) { out.write(dir + m.name, m.data); r.output += (r.output.empty() ? "" : " | ") + dir + m.name; }
                    r.status = kConverted;
                } catch (const Bad& e) { r.status = kRawOnly; r.note = e.what(); }
            } else {
                out.write(base + x.to, v);
                r.output = base + x.to; r.status = kConverted; r.note = "a normal file already";
            }
        } catch (const Bad& e) { r.status = kFailed; r.note = e.what(); }
        rows.push_back(std::move(r));
    }
}

int order_of(const std::string& path) {  // who keeps a shared picture: the plain track before its variants, racers' full models before simple ones
    std::string s = stem_of(path);
    if (path.find('/') != std::string::npos) return 9;
    if (number(s)) return 0;
    if (s[0] == 'P' && s.back() != 'M') return 1;
    if (isdigit((unsigned char)s[0]) || (s[0] == 'P')) return 3;
    if (s[0] == 'S' && s.back() == 'F') return 2;
    if (s[0] == 'M' && number(s.substr(1))) return 5;
    return 4;
}

template <typename F> void on_all_cores(unsigned threads, size_t n, F f) {
    std::atomic<size_t> next{0};
    std::mutex m;
    std::exception_ptr first;
    std::atomic<bool> stop{false};
    std::vector<std::thread> t;
    auto work = [&] {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
        for (size_t i; !stop && (i = next++) < n;) {
            try { f(i); }
            catch (...) { std::lock_guard l(m); if (!first) first = std::current_exception(); stop = true; }
        }
    };
    for (unsigned i = 0; i < threads; ++i) t.emplace_back(work);
    for (auto& x : t) x.join();
    if (first) std::rethrow_exception(first);
}

std::string csv_cell(const std::string& s) {
    if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += '"'; o += c; }
    return o + '"';
}

const char* const kReadme =
    "Sonic Riders, taken apart by the Asset Explorer (Riders Rebuilt)\r\n"
    "=========================================================\r\n\r\n"
    "These files come from your own disc (and Riders Rebuilt's own extras). They are for your personal use: please don't share or upload them.\r\n\r\n"
    "Tracks           each track as a 3D model, its objects, pictures, collision and lists\r\n"
    "Racers           every racer on every Extreme Gear, and their animations\r\n"
    "Story scenes     the actors and places of the story scenes, with their animations\r\n"
    "Menus and other  pictures and texts of the menus\r\n"
    "Sound            music, voices and sound effects (WAV)\r\n"
    "Movies           the videos (MP4)\r\n"
    "Riders Rebuilt   what this project added: new gears and racers, Running Gear, effects, voices. Not from your disc:\r\n"
    "                 made by the people named in the CREDITS files next to it. Ask them before you use it elsewhere.\r\n"
    "Data             gear and racer numbers, words in the program\r\n"
    "Disc files       every file exactly as it is on the disc\r\n"
    "Unpacked parts   the pieces inside the packed files, in the game's own formats\r\n\r\n"
    "How to open them: .glb files open in Blender (File > Import > glTF 2.0) and in Windows' 3D Viewer.\r\n"
    ".csv files open in Excel or LibreOffice. .json files are plain text.\r\n\r\n"
    "index.csv lists every single thing on the disc: where it was, what it is, which file it became, or why it\r\n"
    "could not be converted. index.json has the same list for programs.\r\n\r\n"
    "When the same picture, model or sound is on the disc more than once, it is written one time.\r\n"
    "The index then gives the same file for all of them, so look there when a folder seems to miss something.\r\n";
}  // namespace

static std::string wrong_disc(const Disc& d) {
    size_t packed = 0;
    if (d.id == "GXEE8P" && d.revision == 0) return {};
    for (auto& f : d.files) if (f.path == "_Main.rel" || f.path == "PS00" || f.path == "1" || f.path == "VOICE_E.AFS") ++packed;
    if (packed >= 3) return {};  // another version, or a changed copy: every format is recognised by itself
    return "This is the disc of \"" + clean_name(d.title) + "\", not Sonic Riders for the GameCube. Pick your Sonic Riders disc image.";
}

bool is_game_folder(const fs::path& folder) {
    Options o;
    o.game_folder = folder;
    return !folder.empty() && !find_extras(o).empty();
}

DiscCheck check_disc(const fs::path& image) {
    try {
        auto d = open_disc(image);
        std::string w = wrong_disc(*d);
        if (!w.empty()) return {false, w};
        uint64_t end = 0;
        for (auto& f : d->files) end = std::max<uint64_t>(end, f.offset + f.size);
        std::string t = d->id == "GXEE8P" && d->revision == 0 ? "Sonic Riders (USA)" : "A changed or other version of Sonic Riders (" + d->id + ")";
        if (end > d->size) return {true, t + ". Careful: this copy is not complete, so some files will be missing."};
        return {true, t + fmt(" - %zu files", d->files.size())};
    } catch (const std::exception& e) { return {false, e.what()}; }
}

Result extract_everything(const Options& opt, Progress& pg) {
    Result res;
    auto t0 = std::chrono::steady_clock::now();
    Output out;
    std::vector<Plan> plans;
    std::vector<const DiscFile*> files;
    std::string head;
    std::vector<Row> extra_rows;
    std::unique_ptr<Disc> disc;  // `files` points into it, also while the index is written
    try {
        pg.say("Opening the disc image");
        disc = open_disc(opt.image);
        std::string w = wrong_disc(*disc);
        if (!w.empty()) throw Bad(w);
        out.root = fs::absolute(opt.folder) / "Sonic Riders extracted";
        res.folder = out.root;
        out.write("READ ME.txt", std::string(kReadme));

        for (auto& f : disc->files) files.push_back(&f);
        std::stable_sort(files.begin(), files.end(), [](auto* a, auto* b) {
            int x = order_of(a->path), y = order_of(b->path);
            if (x != y) return x < y;
            return a->path.size() != b->path.size() ? a->path.size() < b->path.size() : a->path < b->path;
        });
        unsigned threads = opt.threads ? opt.threads : std::clamp(std::thread::hardware_concurrency(), 2u, 17u) - 1;
        head = "{\n  \"disc\": {\"id\": " + json_text(disc->id) + ", \"title\": " + json_text(disc->title) + fmt(", \"revision\": %d, \"image\": \"%s\"},\n", disc->revision, disc->kind.c_str());

        Planner planner(*disc, opt);
        plans.resize(files.size());
        pg.total = files.size();
        pg.say("Looking at every file on the disc");
        on_all_cores(threads, files.size(), [&](size_t i) {
            if (pg.cancel) throw Cancelled();
            plans[i] = planner.plan(*files[i]);
            ++pg.done;
        });

        // the first file (in the order above) that has something keeps it; the others point there
        struct Owner { std::string path; size_t file, item; };
        std::map<Hash, Owner> owners;
        std::set<std::string> taken;
        struct Same { size_t file, item; Hash key; };
        std::vector<Same> same;
        std::map<std::string, std::string> moved;  // a planned file name -> the file that really holds it
        std::vector<std::vector<size_t>> todo(files.size());
        uint64_t cost = 0, guess = 0;
        unsigned count = 0;
        for (size_t f = 0; f < plans.size(); ++f)
            for (size_t i = 0; i < plans[f].items.size(); ++i) {
                Item& it = plans[f].items[i];
                Hash key = Hash(it.key).add(uint64_t(it.cat));
                if (owners.count(key)) { same.push_back({f, i, key}); continue; }
                std::string path = it.output;
                size_t dot = path.rfind('.'), slash = path.rfind('/');
                if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) dot = path.size();
                for (int k = 2; !taken.insert(lower(path)).second; ++k) path = it.output.substr(0, dot) + fmt(" (%d)", k) + it.output.substr(dot);
                it.output = path;
                owners.emplace(key, Owner{path, f, i});
                todo[f].push_back(i);
                cost += it.cost; guess += it.guess; ++count;
            }
        const bool extras = opt.categories >> kExtras & 1;
        if (extras) for (auto& x : find_extras(opt)) guess += x.size * 2;
        std::error_code e;
        auto space = fs::space(out.root, e);
        if (opt.pretend_free) space.available = opt.pretend_free;
        if (!e && space.available < guess / 10 * 8)
            throw Bad(fmt("There is not enough free space. About %.1f GB is needed there and %.1f GB is free. Pick another drive, or untick something.", double(guess) / 1e9, double(space.available) / 1e9));

        pg.done = 0; pg.total = std::max<uint64_t>(cost, 1); pg.items = 0; pg.all_items = count;
        // big jobs first, so that the last seconds are not one long movie
        std::vector<size_t> jobs(files.size());
        std::vector<uint64_t> weight(files.size());
        for (size_t f = 0; f < jobs.size(); ++f) { jobs[f] = f; for (size_t i : todo[f]) weight[f] += plans[f].items[i].cost; }
        std::stable_sort(jobs.begin(), jobs.end(), [&](size_t a, size_t b) { return weight[a] > weight[b]; });

        auto finish_row = [&](size_t f, const Item& it, bool good, const std::string& note) {
            for (size_t r : it.rows) {
                Row& row = plans[f].rows[r];
                if (it.cat == kParts) {
                    if (good) row.unpacked = it.output;
                    continue;
                }
                if (good) {
                    if (row.status != kFailed) row.status = kConverted;
                    row.output += (row.output.empty() ? "" : " | ") + it.output;
                    if (!note.empty()) row.note += (row.note.empty() ? "" : "; ") + note;
                } else {
                    row.status = kFailed;
                    row.note += (row.note.empty() ? "" : "; ") + note;
                }
            }
        };
        try {
            if (extras) extract_extras(opt, *disc, out, pg, extra_rows);
            on_all_cores(threads, jobs.size(), [&](size_t j) {
                size_t f = jobs[j];
                if (todo[f].empty()) return;
                if (pg.cancel) throw Cancelled();
                Context c{*disc, out, pg, opt, nullptr, nullptr, {}};
                Buffer raw;
                Archive a;
                std::string open_error;
                bool need = std::any_of(todo[f].begin(), todo[f].end(), [&](size_t i) { return plans[f].items[i].cat != kDiscFiles; });
                if (need) {
                    try {
                        raw = disc->get(*files[f]);
                        if (is_packed(raw) || !archive_parts(raw).empty()) { a = take_apart(files[f], std::move(raw)); c.a = &a; } else c.raw = &raw;
                    } catch (const Bad& b) { open_error = b.what(); }
                }
                for (size_t i : todo[f]) {
                    if (pg.cancel) throw Cancelled();
                    Item& it = plans[f].items[i];
                    pg.say(it.output);
                    c.note.clear();
                    try {
                        if (it.cat != kDiscFiles && !open_error.empty()) throw Bad(open_error);
                        if (it.write) c.note = it.write(c, it.output);
                        else { Buffer b = it.make(c); out.write(it.output, b); }
                        finish_row(f, it, true, c.note);
                        it.note = "ok";
                    } catch (const Cancelled&) { throw; }
                    catch (const DiskFull&) { throw; }
                    catch (const WriteFailed&) { throw; }
                    catch (const std::bad_alloc&) { finish_row(f, it, false, "not enough memory"); }
                    catch (const std::exception& x) {
                        finish_row(f, it, false, x.what());
                        if (it.cat == kDiscFiles) { plans[f].rows[0].status = kFailed; plans[f].rows[0].note = x.what(); }
                    }
                    if (it.note != "ok") it.note = "failed";
                    it.make = nullptr; it.write = nullptr;
                    pg.done += it.cost; ++pg.items;
                }
            });
            res.ok = true;
        } catch (const Cancelled&) { res.cancelled = true; res.message = "Stopped. Everything finished so far is in the folder."; }
        catch (const DiskFull&) { res.message = "The drive is full. Free some space or pick another drive, then start again. Everything finished so far is in the folder."; }
        catch (const WriteFailed&) { res.message = "Writing to the folder stopped working. Is the drive full, or was it unplugged? Everything finished so far is in the folder."; }
        // items with the same content as another one
        for (auto& s : same) {
            Item& it = plans[s.file].items[s.item];
            const Owner& o = owners[s.key];
            const Item& real = plans[o.file].items[o.item];
            if (it.output != o.path) moved.emplace(it.output, o.path);
            it.output = o.path;
            if (real.note == "ok") finish_row(s.file, it, true, "the same as in " + files[o.file]->path);
            else if (res.ok) {
                std::string why = "the same as in " + files[o.file]->path + ", which failed";
                finish_row(s.file, it, false, why);
            } else it.note = "later";
        }
        // rows that were given their file name in advance (moves inside a story scene actor's file)
        for (auto& p : plans) for (Row& r : p.rows) if (r.status == kConverted && r.in_actor) { auto m = moved.find(r.output); if (m != moved.end()) r.output = m->second; }
        if (!res.ok)  // what was still to do when it stopped
            for (size_t f = 0; f < plans.size(); ++f)
                for (auto& it : plans[f].items) {
                    if (it.cat == kParts || it.note == "ok" || it.note == "failed") continue;
                    if (it.cat == kDiscFiles) { if (plans[f].rows[0].status == kRawOnly) plans[f].rows[0].status = kNotReached; continue; }
                    for (size_t r : it.rows) { Row& row = plans[f].rows[r]; row.status = kNotReached; row.note = "it was stopped before this"; }
                }
    } catch (const Cancelled&) { res.cancelled = true; res.message = "Stopped."; return res; }
    catch (const DiskFull&) { res.message = "The drive is full. Free some space or pick another drive, then start again."; return res; }
    catch (const std::bad_alloc&) { res.message = "The computer ran out of memory. Close other programs and try again."; return res; }
    catch (const std::exception& e) { res.message = e.what(); return res; }

    // ---- the index
    std::vector<size_t> by_name(files.size());
    for (size_t i = 0; i < by_name.size(); ++i) by_name[i] = i;
    std::sort(by_name.begin(), by_name.end(), [&](size_t a, size_t b) { return files[a]->path < files[b]->path; });
    std::string csv = "\xEF\xBB\xBFsource file,part,type,offset,size,result,output,original or unpacked file,note\r\n", js = head + "  \"items\": [\n";
    bool first = true;
    plans.emplace_back();
    plans.back().rows = std::move(extra_rows);
    by_name.push_back(plans.size() - 1);
    for (size_t f : by_name)
        for (Row& r : plans[f].rows) {
            if (r.status == kRawOnly && r.note.empty()) r.note = "kept in its original format";
            if (r.part.empty() && (opt.categories & 1) && r.status != kFailed && r.status != kNotReached) {
                r.unpacked = r.source.starts_with("sys/") ? "Disc files/System/" + r.source.substr(4) : "Disc files/" + r.source;
            }
            std::string type = r.type.starts_with("picture") ? "picture" : r.type.starts_with("text (") ? "text" : r.type;
            ++res.by_type[type][r.status];
            if (r.part.empty()) ++res.files;
            (r.status == kConverted ? res.converted : r.status == kRawOnly ? res.raw_only : r.status == kFailed ? res.failed : r.status == kNotChosen ? res.not_chosen : r.status == kNotReached ? res.not_reached : res.files) += r.status != kEmpty;
            csv += csv_cell(r.source) + "," + csv_cell(r.part) + "," + csv_cell(r.type) + fmt(",%llu,%llu,", (unsigned long long)r.offset, (unsigned long long)r.size) + kStatus[r.status] + "," + csv_cell(slashless(r.output)) + "," + csv_cell(slashless(r.unpacked)) + "," + csv_cell(r.note) + "\r\n";
            js += std::string(first ? "" : ",\n") + "    {\"source\": " + json_text(r.source) + ", \"part\": " + json_text(r.part) + ", \"type\": " + json_text(r.type) +
                  fmt(", \"offset\": %llu, \"size\": %llu, \"result\": \"%s\", \"output\": ", (unsigned long long)r.offset, (unsigned long long)r.size, kStatus[r.status]) + json_text(r.output) + ", \"unpacked\": " + json_text(r.unpacked) + ", \"note\": " + json_text(r.note) + "}";
            first = false;
        }
    js += "\n  ]\n}\n";
    try { out.write("index.csv", csv); out.write("index.json", js); }
    catch (const std::exception&) { if (res.ok) { res.ok = false; res.message = "The index could not be written (is index.csv open in another program, or the drive full?)."; } }
    res.bytes = out.bytes;
    res.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (res.ok) res.message = "Done.";
    pg.done = pg.total.load();
    return res;
}
}
