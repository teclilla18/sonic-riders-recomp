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
};

Model read_racer_model(std::span<const uint8_t> bytes, bool geometry_only = false);
void read_racer_textures(std::span<const uint8_t> bytes, Model& model);

}
