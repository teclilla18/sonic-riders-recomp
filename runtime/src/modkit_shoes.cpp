#include "modkit_shoes.h"

#ifdef _WIN32
#define CGLTF_IMPLEMENTATION
#include "third_party/cgltf.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string_view>

extern "C" {
int mods_count(void);
int mods_enabled(int);
const char* mods_base_dir(void);
const char* mods_folder(int);
void rt_log(const char*, ...);
}

namespace modkit {

void select_sonic_shoes(Model& model) {
    // PS00's knees start the shoe chains. The collar and tongue share the
    // knee weights, while triangles up the blue shins also use the hip.
    constexpr unsigned knee[] = {61, 66};
    constexpr unsigned knee_to_toe = 3;
    std::vector<Mesh> shoes;
    unsigned sides = 0;
    for (const auto& mesh : model.meshes) {
        if (mesh.gear || mesh.hidden) continue;
        Mesh half[2]{{mesh.node, mesh.texture, mesh.alpha, false, {}},
                     {mesh.node, mesh.texture, mesh.alpha, false, {}}};
        half[0].shoe_side = 'L';
        half[1].shoe_side = 'R';
        for (size_t i = 0; i + 2 < mesh.vertices.size(); i += 3) {
            auto tri = std::span(mesh.vertices).subspan(i, 3);
            for (unsigned side = 0; side < std::size(half); ++side) {
                const unsigned first = knee[side], last = first + knee_to_toe;
                const bool attached_to_shoe = std::ranges::all_of(tri, [=](const Vertex& vertex) {
                    bool attached = false;
                    for (size_t k = 0; k < vertex.weights.size(); ++k) {
                        if (vertex.weights[k] <= 0) continue;
                        if (vertex.joints[k] < first || vertex.joints[k] > last) return false;
                        attached = true;
                    }
                    return attached;
                });
                if (attached_to_shoe)
                    half[side].vertices.insert(half[side].vertices.end(), tri.begin(), tri.end());
            }
        }
        for (unsigned i = 0; i < 2; ++i) {
            if (half[i].vertices.empty()) continue;
            sides |= 1u << i;
            shoes.push_back(std::move(half[i]));
        }
    }
    if (sides != 3) throw std::runtime_error("could not identify both of Sonic's shoes");
    model.meshes = std::move(shoes);
}

namespace {
namespace fs = std::filesystem;
using Triangle = std::array<uint32_t, 3>;

struct ShoeEdit {
    Vertex stock;
    Vec3 position{};
    bool seen = false;
};

using PartTriangles = std::array<std::vector<Triangle>, 2>;

Triangle triangle_key(Triangle tri) {
    std::ranges::sort(tri);
    return tri;
}

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void require_accessor(const cgltf_accessor* a, cgltf_type type, cgltf_component_type component) {
    require(a && a->type == type && a->component_type == component && !a->is_sparse &&
            a->buffer_view && !a->buffer_view->has_meshopt_compression && a->count <= 65536,
            "unsupported shoe vertex data");
}

uint32_t vertex_id(const cgltf_accessor* uv, size_t index) {
    float id[2];
    require(cgltf_accessor_read_float(uv, index, id, 2), "could not read shoe vertex ID");
    for (float& value : id) {
        value *= kShoeVertexGrid;
        require(value >= 0 && value < kShoeVertexGrid && value == std::floor(value),
                "shoe ID UV map was changed");
    }
    return unsigned(id[0]) + unsigned(id[1]) * kShoeVertexGrid;
}

void read_shoes(const fs::path& path, const Model& stock, std::span<uint8_t> archive) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto length = in.tellg();
    require(length > 0 && length <= 8 * 1024 * 1024, "shoe GLB could not be read or is too large");
    std::vector<char> bytes(static_cast<size_t>(length));
    in.seekg(0);
    require(bool(in.read(bytes.data(), length)), "could not read shoe GLB");

    cgltf_options options{};
    cgltf_data* parsed = nullptr;
    require(cgltf_parse(&options, bytes.data(), bytes.size(), &parsed) == cgltf_result_success,
            "invalid shoe GLB");
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(parsed, cgltf_free);
    require(data->file_type == cgltf_file_type_glb && data->buffers_count == 1 && !data->buffers[0].uri &&
            !data->extensions_required_count && data->bin && data->nodes_count == 2 && data->meshes_count == 2,
            "export the two shoes as one binary glTF file");
    require(cgltf_load_buffers(&options, data.get(), nullptr) == cgltf_result_success &&
            cgltf_validate(data.get()) == cgltf_result_success, "invalid shoe GLB buffers");

    PartTriangles expected, actual;
    std::map<uint32_t, ShoeEdit> edits;
    for (const auto& mesh : stock.meshes) {
        for (size_t i = 0; i < mesh.vertices.size(); i += 3) {
            Triangle tri{};
            for (unsigned k = 0; k < 3; ++k) {
                const auto& v = mesh.vertices[i+k];
                require(v.source_position && v.source_position < kShoeVertexGrid*kShoeVertexGrid &&
                        v.source_encoding >= 1 && v.source_encoding <= 10,
                        "unsupported stock shoe vertex encoding");
                tri[k] = v.source_position;
                edits.try_emplace(tri[k], ShoeEdit{v});
            }
            expected[mesh.shoe_side == 'R'].push_back(triangle_key(tri));
        }
    }
    unsigned sides = 0;
    for (const auto& node : std::span(data->nodes, data->nodes_count)) {
        std::string_view name = node.name ? node.name : "";
        require((name == "shoe_L" || name == "shoe_R") && node.mesh && !node.parent &&
                !node.children_count && !node.skin, "keep both shoe object names");
        const unsigned side = name == "shoe_R";
        require(!(sides & (1u << side)), "duplicate shoe object");
        sides |= 1u << side;
        float matrix[16];
        cgltf_node_transform_local(&node, matrix);
        for (unsigned i = 0; i < 16; ++i)
            require(std::abs(matrix[i] - float(i % 5 == 0)) < 1e-5f, "edit the shoes in Blender Edit Mode");

        for (const auto& prim : std::span(node.mesh->primitives, node.mesh->primitives_count)) {
            require(prim.type == cgltf_primitive_type_triangles && !prim.targets_count && !prim.has_draco_mesh_compression,
                    "unsupported shoe faces");
            const auto* positions = cgltf_find_accessor(&prim, cgltf_attribute_type_position, 0);
            const auto* ids = cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, 1);
            require_accessor(positions, cgltf_type_vec3, cgltf_component_type_r_32f);
            require_accessor(ids, cgltf_type_vec2, cgltf_component_type_r_32f);
            require(positions->count == ids->count, "shoe vertex IDs are missing");
            if (prim.indices) {
                auto component = prim.indices->component_type;
                require(component == cgltf_component_type_r_8u || component == cgltf_component_type_r_16u ||
                        component == cgltf_component_type_r_32u, "invalid shoe index format");
                require_accessor(prim.indices, cgltf_type_scalar, component);
            }
            const size_t count = prim.indices ? prim.indices->count : positions->count;
            require(count && count % 3 == 0 && actual[side].size() + count/3 <= expected[side].size(),
                    "shoe topology changed");
            for (size_t i = 0; i < count; i += 3) {
                Triangle tri{};
                for (unsigned k = 0; k < 3; ++k) {
                    const size_t index = prim.indices ? cgltf_accessor_read_index(prim.indices, i+k) : i+k;
                    require(index < positions->count, "shoe index out of range");
                    tri[k] = vertex_id(ids, index);
                    auto edit = edits.find(tri[k]);
                    require(edit != edits.end(), "shoe vertex ID does not match the disc model");
                    Vec3 position{};
                    require(cgltf_accessor_read_float(positions,index,position.data(),3), "could not read shoe vertex");
                    for (unsigned axis = 0; axis < 3; ++axis) {
                        const float delta = position[axis] - edit->second.stock.position[axis];
                        require(std::abs(delta) <= 0.5f, "shoe vertex moved too far");
                        require(!edit->second.seen || std::abs(position[axis] - edit->second.position[axis]) < 1e-5f,
                                "a shared shoe vertex was split");
                    }
                    edit->second.position = position;
                    edit->second.seen = true;
                }
                actual[side].push_back(triangle_key(tri));
            }
        }
        std::ranges::sort(actual[side]);
        std::ranges::sort(expected[side]);
        require(actual[side] == expected[side], "shoe topology changed");
    }

    // Stage all encoded positions before writing any of them.
    struct Write { size_t offset; uint32_t value; unsigned width; };
    std::vector<Write> writes;
    for (const auto& [offset, edit] : edits) {
        const unsigned encoding = edit.stock.source_encoding;
        const unsigned width = encoding == 1 ? 4 : 2;
        require(edit.seen && offset <= archive.size() && 3*width <= archive.size() - offset,
                "unmapped stock shoe vertex");
        for (unsigned axis = 0; axis < 3; ++axis) {
            uint32_t bits;
            if (width == 4) bits = std::bit_cast<uint32_t>(edit.position[axis]);
            else {
                float fixed = std::round(std::ldexp(edit.position[axis], 2*(int(encoding)-2)));
                require(fixed >= -32768 && fixed <= 32767, "shoe position exceeds the game's vertex format");
                bits = uint16_t(int16_t(fixed));
            }
            writes.push_back({offset+axis*width, bits, width});
        }
    }
    for (const auto& write : writes)
        for (unsigned i = 0; i < write.width; ++i)
            archive[write.offset+i] = uint8_t(write.value >> (8*(write.width-i-1)));
}
} // namespace
} // namespace modkit

extern "C" int modkit_apply_sonic_shoes(uint8_t* archive, size_t size) {
    namespace fs = std::filesystem;
    try {
        for (int i = mods_count(); i-- > 0;) {
            if (!mods_enabled(i)) continue;
            auto path = fs::path(mods_base_dir()) / mods_folder(i) / "gear" / "Sonic's Shoes.glb";
            std::error_code status;
            if (!fs::exists(path, status) && !status) continue;
            auto stock = modkit::read_racer_model({archive,size});
            modkit::select_sonic_shoes(stock);
            modkit::read_shoes(path, stock, {archive,size});
            rt_log("[modkit] Sonic's Shoes applied from %s", mods_folder(i));
            return 1;
        }
        return 0;
    } catch (const std::exception& error) {
        rt_log("[modkit] Sonic's Shoes ignored: %s", error.what());
        return -1;
    }
}
#endif
