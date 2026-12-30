// The game's model, animation and camera files ("NGIF": Ninja for the GameCube) and glTF output.
#pragma once
#include <map>

#include "formats.h"

namespace ex {
using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>;
using Matrix = std::array<float, 16>;  // column-major

struct Chunks {  // where the parts of one NGIF file are
    size_t base = 0;                        // pointers count from here
    std::map<std::string, size_t> at;       // chunk tag -> offset of the chunk
    std::string name;                       // the original file name, when kept ("snc.gno")
    bool has(const char* t) const { return at.count(t) != 0; }
};
Chunks read_chunks(View file);

struct Vertex {
    Vec3 position{}, normal{};
    std::array<float, 2> uv{}, uv2{};
    std::array<uint8_t, 4> colour{255, 255, 255, 255};
    std::array<uint16_t, 4> joints{};
    std::array<float, 4> weights{};
    uint32_t source = 0;  // index in its position list (face shapes use the same index)
    bool operator==(const Vertex&) const = default;
};
struct Stage { uint32_t flags; int texture; };
struct Material { Vec3 ambient{1, 1, 1}, diffuse{1, 1, 1}, specular{}; float alpha = 1, power = 0; uint32_t flags = 0, src = 4, dst = 5; std::vector<Stage> stages; };
struct Mesh {
    int node = 0, material = -1, list = 0;
    unsigned blend = 1;  // 1 solid, 2 see-through, 4 cut-out
    bool has_normal = false, has_uv = false, has_uv2 = false, has_colour = false, weighted = false, hidden = false;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};
struct Bone { int parent; Matrix inverse_bind; Vec3 euler; uint32_t flags; };
struct Shape { std::vector<std::vector<Vec3>> positions; };  // [vertex list][vertex]
struct Model {
    std::string name;
    std::vector<Bone> bones;
    std::vector<Material> materials;
    std::vector<Mesh> meshes;
    std::vector<std::string> textures;  // names from the model's own list (may be empty)
    unsigned texture_count = 0;
    std::vector<size_t> list_sizes;
    std::vector<Shape> shapes;
    std::vector<std::string> notes;
};
Model read_model(View file);
void read_shapes(View file, Model& m);  // NGMT

struct Key { float frame; Quat value; std::array<float, 4> handle{}; };  // handle: curved keys, two control points relative to the key (left x y, right x y)
struct Track { uint32_t flags = 0, interpolation = 0, id = 0, mask = 0; float start = 0, end = 0; unsigned axes = 0; bool curved = false; std::vector<Key> keys; Quat at(float f) const; };
struct Motion { std::string name; uint32_t type = 0; float first = 0, last = 0, rate = 30; std::vector<Track> tracks; int max_id = -1; unsigned stray = 0; };  // stray: keys out of order, left out
// `chunk`: NGMO node motion, NGMA material motion, NGMM shape motion, NGMC camera motion, NGML light motion
Motion read_motion(View file, const char* chunk);
std::string motion_json(View file);  // every motion and camera in the file, in plain numbers

// One .glb: any number of models side by side, each with its own animations.
struct Scene {
    struct Place { Vec3 at, turn, size; };  // turn in degrees
    struct Entry { Model model; std::vector<Picture> pictures; std::vector<std::string> picture_names; std::vector<Motion> motions, shape_motions; std::vector<Place> places; };
    std::vector<Entry> entries;
    std::vector<std::string> notes;  // what could not be carried over
    size_t triangles = 0;
    Buffer glb(bool with_clips = true);
};

struct Pose { Vec3 t{}, s{1, 1, 1}; Quat r{0, 0, 0, 1}; };
Pose rest_pose(const Model& m, size_t bone);   // to its parent
Pose world_pose(const Model& m, size_t bone);  // in the model's space

// Plain triangles (collision walls): [x y z] x 3 per triangle
Buffer triangles_glb(const std::vector<std::pair<std::string, std::vector<Vec3>>>& groups);
}
