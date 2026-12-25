#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace modkit {

using Vec3 = std::array<float, 3>;
using Matrix = std::array<float, 16>; // column-major

struct Vertex {
    Vec3 position;
    Vec3 normal;
    std::array<float, 2> uv;
    std::array<uint16_t, 4> joints{};
    std::array<float, 4> weights{};
    uint32_t source_position = 0;
    unsigned source_encoding = 0;
};

struct Mesh {
    int node;
    int texture;
    const char* alpha;
    bool gear = false;
    std::vector<Vertex> vertices;
    bool hidden = false;
    int hand_pose = -1;
    char hand_side = 0;
    char shoe_side = 0;
    int material = -1;
};

// The game's material: lighting colours, see-through amount and every texture
// stage (the first is the base colour; later stages are extra layers such as
// a shine map, kept with their raw GX flags).
struct Material {
    std::array<float, 3> ambient{1, 1, 1}, diffuse{1, 1, 1}, specular{};
    float alpha = 1, power = 0;
    struct Stage { uint32_t flags; int texture; };
    std::vector<Stage> stages;
};

struct Bone {
    int parent;
    Matrix inverse_bind;
    Vec3 euler;
    uint32_t flags;
};

struct Texture {
    unsigned width, height;
    std::vector<uint8_t> rgba;
};

struct Model {
    bool has_gear = false;
    size_t texture_start = 0;
    std::vector<Mesh> meshes;
    std::vector<Bone> bones;
    std::vector<Texture> textures;
    std::vector<Material> materials;
};

Model read_racer_model(std::span<const uint8_t> bytes, bool geometry_only = false);
void read_racer_textures(std::span<const uint8_t> bytes, Model& model);

}
