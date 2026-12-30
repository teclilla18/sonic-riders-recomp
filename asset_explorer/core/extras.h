// Riders Rebuilt's own additions (added racers and gears, Running Gear, effects, voices): most are normal files already;
// these turn the few formats of the game's own runtime into normal ones. All little-endian.
#pragma once
#include "ninja.h"

namespace ex {
struct NamedFile { std::string name; Buffer data; };
std::vector<Motion> run_clips(View file, const Model& racer, bool shadow);  // .rrskate: running and skating
std::vector<Motion> drift_clips(View file, const Model& racer);             // .rrdrift
Motion card_pose(View file, const Model& racer);                            // .rrpose: a stance, as a clip of one picture
std::vector<NamedFile> boost_effect(View file);  // .rrfx: meshes (.glb), pictures (.png)
std::vector<NamedFile> boost_sounds(View file);  // .rrsnd
std::vector<NamedFile> jet_files(View file);     // .rrjetfx: pictures, sounds
std::string jet_points(View file);               // .rrjets: where the jets sit, as CSV
}
