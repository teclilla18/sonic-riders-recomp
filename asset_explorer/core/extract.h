// Takes a whole disc apart: plan, convert on all cores, write an index of everything.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>

#include "disc.h"

namespace ex {
enum Category { kDiscFiles, kParts, kPictures, kModels, kAnimations, kSounds, kMovies, kData, kExtras, kCategories };
struct CategoryInfo { const char *key, *title, *detail; unsigned megabytes; };  // megabytes: what the original disc needs
extern const CategoryInfo kCategoryInfo[kCategories];

struct Options {
    fs::path image, folder;  // a folder "Sonic Riders extracted" is made inside `folder`
    fs::path extras;       // the content that comes with the app ("Riders Rebuilt content" beside it), or empty
    fs::path game_folder;  // a player's own Riders Rebuilt folder, or empty: Silver and Blaze as built there from their disc
    unsigned categories = (1u << kCategories) - 1;
    uint64_t pretend_free = 0;  // tests: act as if the drive had only this many free bytes
    unsigned threads = 0;    // 0: one less than the computer has
};
struct Progress {
    std::atomic<bool> cancel{false};
    std::atomic<uint64_t> done{0}, total{1};  // bytes of work, for the bar
    std::atomic<unsigned> items{0}, all_items{0};
    std::mutex m;
    std::string doing;  // plain words
    void say(std::string s) { std::lock_guard l(m); doing = std::move(s); }
    std::string said() { std::lock_guard l(m); return doing; }
};
struct Result {
    bool ok = false, cancelled = false;
    std::string message;  // for the player
    fs::path folder;
    unsigned files = 0, converted = 0, raw_only = 0, failed = 0, not_chosen = 0, not_reached = 0;
    std::map<std::string, std::array<unsigned, 6>> by_type;  // converted, raw only, failed, not chosen, empty, not reached (stopped before)
    uint64_t bytes = 0;
    double seconds = 0;
};
// Never throws for a bad disc, a full drive or a bad file: the message says what happened.
Result extract_everything(const Options& o, Progress& p);
// "Sonic Riders (USA)" or a sentence that says what is wrong with the picked file. ok: it can be used.
bool is_game_folder(const fs::path& folder);  // has something of Riders Rebuilt's own content
struct DiscCheck { bool ok; std::string text; };
DiscCheck check_disc(const fs::path& image);
}
