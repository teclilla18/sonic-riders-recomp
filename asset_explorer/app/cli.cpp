// Command line form of the extractor, for tests: asset-explorer-cli <image> <folder> [--only a,b] [--threads n] [--cancel-after s] [--check] [--hash]
#include <chrono>
#include <iostream>
#include <thread>

#include "../core/extract.h"
#include "../core/movie.h"
using namespace ex;

int main(int argc, char** argv) {
    Options o;
    double cancel = 0;
    bool check = false, hash = false;
    std::vector<std::string> pos;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) o.threads = unsigned(atoi(argv[++i]));
        else if (a == "--pretend-free" && i + 1 < argc) o.pretend_free = strtoull(argv[++i], nullptr, 10) << 20;
        else if (a == "--extras" && i + 1 < argc) o.extras = argv[++i];
        else if (a == "--game" && i + 1 < argc) o.game_folder = argv[++i];
        else if (a == "--cancel-after" && i + 1 < argc) cancel = atof(argv[++i]);
        else if (a == "--check") check = true;
        else if (a == "--hash") hash = check = true;
        else if (a == "--only" && i + 1 < argc) {
            o.categories = 0;
            std::string l = std::string(",") + argv[++i] + ",";
            for (int c = 0; c < kCategories; ++c) if (l.find(std::string(",") + kCategoryInfo[c].key + ",") != std::string::npos) o.categories |= 1u << c;
        } else pos.push_back(a);
    }
    if (pos.size() == 4 && pos[0] == "yuv") {  // yuv <image> <movie> <out>: the first 120 pictures, undecorated
        auto d = open_disc(pos[1]);
        auto* f = d->find(pos[2]);
        if (!f) return 1;
        write_yuv(pos[3], split_movie(d->get(*f)).video, 120);
        return 0;
    }
    if (pos.size() < (check ? 1u : 2u)) { std::cerr << "usage: asset-explorer-cli <disc image> <folder> [--only disc,parts,pictures,models,animations,sounds,movies,data,extras] [--extras <folder>] [--game <Riders Rebuilt folder>]\n"; return 2; }
    o.image = pos[0];
    if (hash) {  // every byte of every file: the same for the same disc in any kind of image
        try {
            auto d = open_disc(o.image);
            Hash h;
            for (auto& f : d->files) h.add(d->get(f));
            std::cout << fmt("%016llx%016llx %zu files\n", (unsigned long long)h.a, (unsigned long long)h.b, d->files.size());
            return 0;
        } catch (const std::exception& e) { std::cout << "no: " << e.what() << "\n"; return 1; }
    }
    if (check) { auto c = check_disc(o.image); std::cout << (c.ok ? "ok: " : "no: ") << c.text << "\n"; return c.ok ? 0 : 1; }
    o.folder = pos[1];
    Progress p;
    Result r;
    std::atomic<bool> over{false};
    std::thread t([&] { r = extract_everything(o, p); over = true; });
    auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; !over; ++k) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (cancel > 0 && s > cancel) p.cancel = true;
        if (k % 100 == 99) std::cout << fmt("%3.0f s  %3.0f%%  %u of %u  %s\n", s, 100.0 * double(p.done) / double(p.total), p.items.load(), p.all_items.load(), p.said().c_str()) << std::flush;
    }
    t.join();
    std::cout << (r.ok ? "OK: " : r.cancelled ? "CANCELLED: " : "ERROR: ") << r.message << "\n";
    std::cout << fmt("%u disc files, %u converted, %u raw only, %u failed, %u not chosen, %u not reached, %.2f GB written, %.0f s\n", r.files, r.converted, r.raw_only, r.failed, r.not_chosen, r.not_reached, double(r.bytes) / 1e9, r.seconds);
    for (auto& [k, v] : r.by_type) std::cout << fmt("  %-28s converted %6u  raw %5u  failed %4u  not chosen %5u  empty %4u  not reached %5u\n", k.c_str(), v[0], v[1], v[2], v[3], v[4], v[5]);
    return r.ok ? 0 : 1;
}
