#include "gear_icon.h"
#include "modkit.h"
#include "modkit_preview.h"
#include "modkit_archive.h"

#ifdef _WIN32
#include <windows.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

#include "third_party/stb_image_write.h"

extern "C" void modkit_gear_name_ids(int*, int*);

namespace {
using namespace modkit;
namespace fs = std::filesystem;

template<typename T>
std::string numbers(const T& values) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(std::numeric_limits<float>::max_digits10);
    out << '[';
    bool first = true;
    for (auto v : values) {
        if (!first) out << ',';
        out << v;
        first = false;
    }
    out << ']';
    return out.str();
}

std::string array(const std::vector<std::string>& values) {
    std::string s = "[";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) s += ',';
        s += values[i];
    }
    return s + ']';
}

Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t r = 0; r < 4; ++r)
            for (size_t k = 0; k < 4; ++k)
                out[4*c+r] += a[4*k+r] * b[4*c+k];
    return out;
}

Matrix inverse(const Matrix& a) {
    const float det = a[0]*(a[5]*a[10]-a[6]*a[9])
                    - a[4]*(a[1]*a[10]-a[2]*a[9])
                    + a[8]*(a[1]*a[6]-a[2]*a[5]);
    if (!std::isfinite(det) || std::abs(det) < 1e-10f)
        throw std::runtime_error("singular inverse bind matrix");
    Matrix m{
        (a[5]*a[10]-a[6]*a[9])/det, (a[2]*a[9]-a[1]*a[10])/det, (a[1]*a[6]-a[2]*a[5])/det, 0,
        (a[6]*a[8]-a[4]*a[10])/det, (a[0]*a[10]-a[2]*a[8])/det, (a[2]*a[4]-a[0]*a[6])/det, 0,
        (a[4]*a[9]-a[5]*a[8])/det, (a[1]*a[8]-a[0]*a[9])/det, (a[0]*a[5]-a[1]*a[4])/det, 0,
        0, 0, 0, 1
    };
    for (size_t r = 0; r < 3; ++r)
        m[12+r] = -(m[r]*a[12] + m[4+r]*a[13] + m[8+r]*a[14]);
    return m;
}

struct Glb {
    std::vector<uint8_t> binary;
    std::vector<std::string> views, accessors, materials, images, textures;

    size_t view(const void* data, size_t size, unsigned target = 0) {
        while (binary.size() % 4) binary.push_back(0);
        size_t offset = binary.size();
        const auto* first = static_cast<const uint8_t*>(data);
        binary.insert(binary.end(), first, first + size);
        std::string json = "{\"buffer\":0,\"byteOffset\":" + std::to_string(offset)
                         + ",\"byteLength\":" + std::to_string(size);
        if (target) json += ",\"target\":" + std::to_string(target);
        views.push_back(json + '}');
        return views.size()-1;
    }

    template<typename T>
    std::string attribute(const std::vector<T>& data, unsigned component, const char* type,
                          std::string bounds = {}, unsigned target = 34962) {
        size_t id = view(data.data(), data.size()*sizeof(T), target);
        accessors.push_back("{\"bufferView\":" + std::to_string(id)
            + ",\"componentType\":" + std::to_string(component)
            + ",\"count\":" + std::to_string(data.size()) + ",\"type\":\"" + type + "\"" + bounds + '}');
        return std::to_string(accessors.size()-1);
    }

    size_t image(const Texture& texture) {
        std::vector<uint8_t> png;
        auto append = [](void* context, void* bytes, int size) {
            auto& out = *static_cast<std::vector<uint8_t>*>(context);
            auto* data = static_cast<const uint8_t*>(bytes);
            out.insert(out.end(), data, data + size);
        };
        if (!stbi_write_png_to_func(append, &png, texture.width, texture.height, 4,
                                    texture.rgba.data(), 4*texture.width))
            throw std::runtime_error("PNG encoding failed");
        size_t id = view(png.data(), png.size());
        images.push_back("{\"bufferView\":" + std::to_string(id) + ",\"mimeType\":\"image/png\"}");
        textures.push_back("{\"source\":" + std::to_string(images.size()-1) + "}");
        return textures.size()-1;
    }

    std::string primitive(const Mesh& mesh, int texture, bool skin) {
        std::vector<Vec3> positions, normals;
        std::vector<std::array<float, 2>> uv;
        std::vector<std::array<uint16_t, 4>> joints;
        std::vector<std::array<float, 4>> weights;
        Vec3 min = mesh.vertices.front().position, max = min;
        for (const Vertex& v : mesh.vertices) {
            for (size_t k = 0; k < 3; ++k) {
                min[k] = std::min(min[k], v.position[k]);
                max[k] = std::max(max[k], v.position[k]);
            }
            positions.push_back(v.position);
            normals.push_back(v.normal);
            if (texture >= 0) uv.push_back(v.uv);
            if (skin) {
                joints.push_back(v.joints);
                weights.push_back(v.weights);
            }
        }
        std::string material = "{\"doubleSided\":true,\"alphaMode\":\"" + std::string(mesh.alpha)
            + "\",\"pbrMetallicRoughness\":{\"metallicFactor\":0";
        if (texture >= 0) material += ",\"baseColorTexture\":{\"index\":" + std::to_string(texture) + "}";
        materials.push_back(material + "}}");
        std::string result = "{\"attributes\":{\"POSITION\":" + attribute(positions, 5126, "VEC3",
            ",\"min\":" + numbers(min) + ",\"max\":" + numbers(max));
        result += ",\"NORMAL\":" + attribute(normals, 5126, "VEC3");
        if (!uv.empty()) result += ",\"TEXCOORD_0\":" + attribute(uv, 5126, "VEC2");
        if (skin) {
            result += ",\"JOINTS_0\":" + attribute(joints, 5123, "VEC4");
            result += ",\"WEIGHTS_0\":" + attribute(weights, 5126, "VEC4");
        }
        return result + "},\"material\":" + std::to_string(materials.size()-1) + "}";
    }

    std::string rig(const Model& model, std::vector<int>& roots, std::vector<std::string>& nodes) {
        std::vector<std::vector<int>> children(model.bones.size());
        std::vector<Matrix> binds;
        std::vector<int> joints;
        for (size_t i = 0; i < model.bones.size(); ++i) {
            int parent = model.bones[i].parent;
            if (parent < 0) roots.push_back(int(i+1));
            else children[parent].push_back(int(i+1));
            joints.push_back(int(i+1));
            binds.push_back(model.bones[i].inverse_bind);
        }
        for (size_t i = 0; i < binds.size(); ++i) {
            int parent = model.bones[i].parent;
            Matrix local = inverse(binds[i]);
            if (parent >= 0) local = multiply(binds[parent], local);
            std::string node = "{\"name\":\"Joint " + std::to_string(i) + "\",\"matrix\":" + numbers(local);
            if (!children[i].empty()) node += ",\"children\":" + numbers(children[i]);
            nodes.push_back(node + '}');
        }
        return ",\"skins\":[{\"joints\":" + numbers(joints) + ",\"inverseBindMatrices\":"
            + attribute(binds, 5126, "MAT4", {}, 0) + "}]";
    }

    void save(const fs::path& file, const Model& model, bool skin) {
        std::vector<std::string> primitives;
        std::vector<int> image_indices(model.textures.size(), -1);
        for (const auto& mesh : model.meshes) {
            if (mesh.vertices.empty()) continue;
            int texture = -1;
            if (mesh.texture >= 0) {
                int& index = image_indices[mesh.texture];
                if (index < 0) index = int(image(model.textures[mesh.texture]));
                texture = index;
            }
            primitives.push_back(primitive(mesh, texture, skin));
        }
        if (primitives.empty()) throw std::runtime_error("selection has no drawable meshes");

        std::vector<int> roots{0};
        std::vector<std::string> nodes{skin ? "{\"mesh\":0,\"skin\":0}" : "{\"mesh\":0}"};
        std::string skin_json = skin ? rig(model, roots, nodes) : "";
        std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Riders Rebuilt\"},\"scene\":0,\"scenes\":[{\"nodes\":"
            + numbers(roots) + "}],\"nodes\":" + array(nodes) + skin_json
            + ",\"meshes\":[{\"primitives\":" + array(primitives) + "}]"
            + ",\"materials\":" + array(materials);
        if (!images.empty()) json += ",\"images\":" + array(images) + ",\"textures\":" + array(textures);
        while (binary.size() % 4) binary.push_back(0);
        json += ",\"bufferViews\":" + array(views) + ",\"accessors\":" + array(accessors)
              + ",\"buffers\":[{\"byteLength\":" + std::to_string(binary.size()) + "}]}";
        while (json.size() % 4) json += ' ';

        wchar_t temporary[MAX_PATH];
        if (!GetTempFileNameW(file.parent_path().c_str(), L"rrg", 0, temporary))
            throw std::runtime_error("could not stage GLB in build/modkit");
        try {
            std::ofstream stream(fs::path(temporary), std::ios::binary | std::ios::trunc);
            stream.exceptions(std::ios::failbit | std::ios::badbit);
            const uint32_t header[]{0x46546c67, 2, uint32_t(28 + json.size() + binary.size()),
                                    uint32_t(json.size()), 0x4e4f534a};
            stream.write(reinterpret_cast<const char*>(header), sizeof header);
            stream.write(json.data(), json.size());
            const uint32_t bin_header[]{uint32_t(binary.size()), 0x004e4942};
            stream.write(reinterpret_cast<const char*>(bin_header), sizeof bin_header);
            stream.write(reinterpret_cast<const char*>(binary.data()), binary.size());
            stream.close();
            if (!MoveFileExW(temporary, file.c_str(), MOVEFILE_REPLACE_EXISTING))
                throw std::runtime_error("could not install completed GLB");
        } catch (...) {
            DeleteFileW(temporary);
            throw;
        }
    }
};

fs::path export_dir(std::string_view requested) {
    if (requested != "build/modkit" && requested != "build/modkit/" && requested != "build\\modkit")
        throw std::runtime_error("export directory must be build/modkit");
    for (const wchar_t* path : {L"build", L"build/modkit"}) {
        if (!CreateDirectoryW(path, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            throw std::runtime_error("could not create build/modkit");
        DWORD attrs = GetFileAttributesW(path);
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
            (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("build/modkit must be a local directory");
    }
    return fs::absolute(L"build/modkit");
}

struct Selection {
    std::string asset;
    std::string suffix;
    int node = -1;
    bool exclude = false;

    void resolve(const Model& model) {
        if (suffix == "-gear" && !model.has_gear)
            throw std::runtime_error("could not identify the gear mesh in this pack");
        if (node >= int(model.bones.size())) throw std::runtime_error("mesh node out of range");
    }

    bool includes(const Mesh& mesh) const {
        if (mesh.vertices.empty()) return false;
        if (suffix == "-gear" || suffix == "-racer") return mesh.gear != exclude;
        return node < 0 || (mesh.node == node) != exclude;
    }

    bool skinned() const { return suffix != "-gear" && (node < 0 || exclude); }
};

Selection parse_selection(std::string_view asset) {
    Selection result;
    size_t hash = asset.find('#');
    if (hash != std::string_view::npos) {
        std::string_view selector = asset.substr(hash+1);
        if (selector == "gear" || selector == "racer") {
            result.suffix = selector == "gear" ? "-gear" : "-racer";
            result.exclude = selector == "racer";
        } else {
            result.exclude = selector.starts_with("without-node=");
            if (!result.exclude && !selector.starts_with("node="))
                throw std::runtime_error("unknown mesh selection");
            selector.remove_prefix(result.exclude ? 13 : 5);
            auto [end, error] = std::from_chars(selector.data(), selector.data()+selector.size(), result.node);
            if (error != std::errc{} || end != selector.data()+selector.size() || result.node < 0)
                throw std::runtime_error("invalid mesh node");
            result.suffix = (result.exclude ? "-without-node-" : "-node-") + std::to_string(result.node);
        }
        asset = asset.substr(0, hash);
    }
    if (asset.empty() || asset.size() > 128 || asset.starts_with('/') || asset.ends_with('/') ||
        asset.find("//") != std::string_view::npos ||
        asset.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-/") != std::string_view::npos)
        throw std::runtime_error("invalid racer asset path");
    result.asset = asset;
    return result;
}

Model load_model(const char* disc, Selection& selection) {
    const uint8_t* bytes;
    size_t size;
    if (!modkit_unpack(disc, selection.asset.c_str(), &bytes, &size))
        throw std::runtime_error("could not unpack racer asset");
    std::span<const uint8_t> data(bytes, size);
    Model model = read_racer_model(data);
    selection.resolve(model);
    std::erase_if(model.meshes, [&](const Mesh& mesh) { return !selection.includes(mesh); });
    read_racer_textures(data, model);
    return model;
}

void silence() {
    if (_putenv_s("SR_MINIMIZED", "1") || _putenv_s("SR_NOAUDIO", "1") || _putenv_s("SR_NOGAMEPADS", "1"))
        throw std::runtime_error("could not set export environment");
}

template <typename T> void write(std::ostream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof value);
}

void write_gear_names(const char* disc, std::ostream& out) {
    const uint8_t* data;
    size_t size;
    if (!modkit_unpack(disc, "TSGME", &data, &size)) return;
    auto parts = archive_parts({{data,size}});
    int labels[100], defaults[17];
    modkit_gear_name_ids(labels, defaults);
    labels[0] = defaults[0]; // The catalog's representative for default gear is Sonic.

    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        const auto& a = parts[i];
        const auto& b = parts[i+1];
        if (a.group != 40016 || b.group != a.group || b.slot != a.slot+1 || a.slot%2) continue;
        Bytes menu = a.bytes, textures = b.bytes;
        size_t sprites = menu.u32(12);
        if (sprites > menu.data.size()-8 || menu.u32(sprites) < 54) continue;
        size_t first = sprites+8;
        if (menu.f32(first+12) != 94.f/512 || menu.f32(first+16) != 15.f/256) continue;
        unsigned slot = menu.u32(first);
        if (slot >= textures.u16(0)) continue;
        size_t gcix = textures.u32(4+4*slot);
        if (textures.u32(gcix) != 0x47434958u) continue;
        size_t gvr = gcix+8+textures.le32(gcix+4);
        if (textures.u32(gvr) != 0x47565254u || textures.u8(gvr+11) != 8 ||
            textures.u16(gvr+12) != 512 || textures.u16(gvr+14) != 256 ||
            textures.le32(gvr+4) < 40+65536) continue;
        auto c4 = textures.sub(gvr+48,65536);
        constexpr char digits[] = "0123456789abcdef";
        for (unsigned id = 0; id < 100; ++id) {
            int sprite = labels[id];
            if (sprite < 0 || unsigned(sprite) >= menu.u32(sprites)) continue;
            size_t row = first+size_t(sprite)*20;
            if (menu.u32(row) != slot || menu.f32(row+12) != 94.f/512 ||
                menu.f32(row+16) != 15.f/256) continue;
            float px = menu.f32(row+4)*512, py = menu.f32(row+8)*256;
            if (!(px >= 0 && px <= 512-94 && py >= 0 && py <= 256-15)) continue;
            unsigned x0 = unsigned(std::round(px)), y0 = unsigned(std::round(py));
            out << 'N' << digits[id/10] << digits[id%10];
            for (unsigned y = y0; y < y0+15; ++y) {
                for (unsigned x = x0; x < x0+94; ++x) {
                    size_t at = ((y/8)*64+x/8)*32+(y%8)*4+(x%8)/2;
                    out << digits[(c4.u8(at) >> (x%2 ? 0 : 4)) & 15];
                }
            }
            out << '\n';
        }
        return;
    }
}


void write_preview(std::ostream& out, const Model& model) {
    std::vector<int> remap(model.textures.size(), -1);
    uint32_t count = 0, textures = 0;
    for (const auto& mesh : model.meshes) {
        ++count;
        if (mesh.texture >= 0 && remap[mesh.texture] < 0) remap[mesh.texture] = textures++;
    }
    if (!count) throw std::runtime_error("selection has no drawable meshes");
    write(out, ModkitPreviewHeader{MODKIT_PREVIEW_MAGIC, count, textures});
    std::vector<const Texture*> ordered(textures);
    for (size_t i = 0; i < remap.size(); ++i)
        if (remap[i] >= 0) ordered[remap[i]] = &model.textures[i];
    for (const auto* tex : ordered) {
        write(out, ModkitPreviewTexture{tex->width, tex->height});
        out.write(reinterpret_cast<const char*>(tex->rgba.data()), tex->rgba.size());
    }
    for (const auto& mesh : model.meshes) {
        write(out, ModkitPreviewMesh{uint32_t(mesh.vertices.size()), mesh.texture < 0 ? -1 : remap[mesh.texture],
                                    std::string_view(mesh.alpha) == "OPAQUE" ? 0u : 1u});
        for (const auto& v : mesh.vertices) {
            ModkitPreviewVertex record{};
            std::ranges::copy(v.position, record.position);
            std::ranges::copy(v.normal, record.normal);
            std::ranges::copy(v.uv, record.uv);
            write(out, record);
        }
    }
}

} // namespace

extern "C" int modkit_export(const char* disc, const char* request) {
    try {
        silence();
        std::string_view asset(request);
        size_t comma = asset.find(',');
        if (comma == std::string_view::npos)
            throw std::runtime_error("use SR_EXPORT=<asset>,build/modkit");
        fs::path output = export_dir(asset.substr(comma+1));
        auto selection = parse_selection(asset.substr(0, comma));
        auto model = load_model(disc, selection);
        auto name = fs::path(selection.asset).filename().string();
        output /= name + selection.suffix + ".glb";
        Glb{}.save(output, model, selection.skinned());
        return 0;
    } catch (const std::exception& error) {
        fprintf(stderr, "[export] %s\n", error.what());
        return 2;
    }
}

extern "C" int modkit_query(const char* disc, const char* request) {
    fs::path output;
    try {
        silence();
        std::string_view value(request);
        size_t comma = value.find(',');
        if (comma == std::string_view::npos) throw std::runtime_error("missing preview request ID");
        std::string_view id = value.substr(comma+1);
        if (id.empty() || id.size() > 40 || id.find_first_not_of("0123456789-") != std::string_view::npos)
            throw std::runtime_error("invalid preview request ID");
        output = export_dir("build/modkit") / ("query-" + std::string(id) + ".bin");
        std::ofstream out(output, std::ios::binary | std::ios::trunc);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        std::string_view target = value.substr(0, comma);
        if (target == "catalog") {
            auto add = [](const char* name, void* context) {
                *static_cast<std::ostream*>(context) << name << '\n';
            };
            if (!modkit_catalog(disc, add, &out)) throw std::runtime_error("could not read the disc catalog");
            write_gear_names(disc, out);
        } else {
            auto selection = parse_selection(target);
            auto model = load_model(disc, selection);
            write_preview(out, model);
        }
        out.close();
        return 0;
    } catch (const std::exception& error) {
        if (!output.empty()) DeleteFileW(output.c_str());
        fprintf(stderr, "[export] %s\n", error.what());
        return 2;
    }
}
#endif
