// The game's own tables: gear and character numbers, object lists, rails, paths, collision, on-screen text.
#pragma once
#include "ninja.h"

namespace ex {
std::string gears_csv(View rel);       // empty: not found
std::string characters_csv(View rel);
int gear_of_model(View rel, unsigned model);  // which gear uses racer model number `model`; -1: unknown
std::string program_strings(View program);
std::string objects_csv(View part);    // these throw Bad when the part is something else
std::string rails_csv(View part);
std::string path_csv(View part);
Buffer collision_glb(View part);
struct TextTable { unsigned cell = 0, columns = 0; std::vector<std::vector<uint16_t>> lines; };
TextTable text_table(View part, unsigned sheet_width);
Picture draw_text(const TextTable& t, const Picture& font, size_t first, size_t count);
std::string text_json(const TextTable& t);
Picture banner_picture(View bnr);
std::string banner_json(View bnr);
}
