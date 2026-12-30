// Plain names for the original disc's files (facts about the USA disc; anything unknown keeps its file name).
#pragma once
#include "common.h"

namespace ex {
struct RacerName { char letter; const char* name; };
inline constexpr RacerName kRacers[] = {
    {'S', "Sonic"}, {'T', "Tails"}, {'K', "Knuckles"}, {'A', "Amy"}, {'J', "Jet"}, {'M', "Storm"}, {'W', "Wave"}, {'E', "Eggman"}, {'C', "Cream"},
    {'R', "Rouge"}, {'D', "Shadow"}, {'P', "Super Sonic"}, {'0', "NiGHTS"}, {'1', "AiAi"}, {'2', "Ulala"}, {'Z', "E-10000R"}, {'O', "E-10000G"}};
inline constexpr const char* kRacerIds[17] = {"Sonic", "Tails", "Knuckles", "Amy", "Jet", "Storm", "Wave", "Eggman", "Cream", "Rouge", "Shadow",
    "Super Sonic", "NiGHTS", "AiAi", "Ulala", "E-10000R", "E-10000G"};
inline constexpr const char* kTracks[] = {"Practice stage", "Metal City", "Splash Canyon", "Egg Factory", "Green Cave", "Sand Ruins", "Babylon Garden",
    "Digital Dimension", "SEGA Carnival", "Night Chase", "Red Canyon", "Ice Factory", "White Cave", "Dark Desert", "Sky Road", "Babylon Guardian", "SEGA Illusion"};
// record order of the gear table; the game gives the first gear another name for each racer
inline constexpr const char* kGears[41] = {"Default board", "High Booster", "Auto Slider", "Powerful Gear", "Fastest", "Turbo Star", "Speed Balancer", "Blue Star II",
    "Access", "Beginner", "Accelerator", "Trap Gear", "Light Board", "Slide Booster", "Legend", "Magic Carpet", "Air Broom", "Hovercraft", "Chaos Emerald",
    "Faster", "Gambler", "Power Gear", "Opa Opa", "The Crazy", "Berserker", "E-Rider", "Air Tank", "Heavy Bike", "Destroyer", "Omnipotence", "Cover-S",
    "Cover-F", "Cover-P", "Hang-On", "Super Hang-On", "Darkness", "Grinder", "Advantage-S", "Advantage-F", "Advantage-P", "Cannonball"};
struct FileName { const char *file, *name; };
inline constexpr FileName kSongs[] = {
    {"S1", "Metal City and Night Chase"}, {"S2", "Splash Canyon and Red Canyon"}, {"S3", "Egg Factory and Ice Factory"}, {"S4", "Green Cave and White Cave"},
    {"S5", "Sand Ruins and Dark Desert"}, {"S6", "Babylon Garden and Sky Road"}, {"S7", "Digital Dimension and Babylon Guardian"}, {"S8", "SEGA Carnival and SEGA Illusion"},
    {"S20", "Main menu"}, {"S24", "Title screen"}, {"S30", "Results"}, {"S32", "Final lap"}, {"SV1", "Survival"}, {"TUTO", "Tutorial"},
    {"OP_E", "Opening"}, {"OP_EPL2", "Opening (version 2)"}, {"ED_E", "Ending"}, {"ED_EPL2", "Ending (version 2)"}};
inline constexpr FileName kBanks[] = {
    {"10SONIC", "Sonic"}, {"10TAILS", "Tails"}, {"10KNUCK", "Knuckles"}, {"10AMY", "Amy"}, {"10JET", "Jet"}, {"10STORM", "Storm"}, {"10WAVE", "Wave"},
    {"10EGGM", "Eggman"}, {"10CREAM", "Cream"}, {"10ROUGE", "Rouge"}, {"10SHADO", "Shadow"}, {"10SS", "Super Sonic"}, {"10AIAI", "AiAi"}, {"10ULALA", "Ulala"},
    {"10ER1", "E-10000G"}, {"10ER2", "E-10000R"}};
inline const char* racer_name(char l) { for (auto& r : kRacers) if (r.letter == l) return r.name; return nullptr; }
template <size_t N> const char* look_up(const FileName (&t)[N], std::string_view k) { for (auto& e : t) if (k == e.file) return e.name; return nullptr; }
}
