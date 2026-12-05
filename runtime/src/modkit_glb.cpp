#include "gear_icon.h"
#include "modkit.h"
#include "modkit_preview.h"
#include "modkit_archive.h"
#include "modkit_motion.h"
#include "modkit_stage.h"
#include "modkit_names.h"
#include "modkit_shoes.h"

#ifdef _WIN32
#include <windows.h>

#include <algorithm>
#include <charconv>
#include <cstdio>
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

struct LocalPose {
    Vec3 translation, scale;
    Quat rotation;
};

LocalPose local_pose(const Matrix& m) {
    LocalPose pose{{m[12],m[13],m[14]}, {}, {}};
    Matrix r = m;
    for (size_t col=0;col<3;++col) {
        size_t k=4*col;
        pose.scale[col]=std::sqrt(m[k]*m[k]+m[k+1]*m[k+1]+m[k+2]*m[k+2]);
        if (!(pose.scale[col]>0)) throw std::runtime_error("invalid bind scale");
        for (size_t i=0;i<3;++i) r[k+i] /= pose.scale[col];
    }
    auto& q=pose.rotation;
    const float trace=r[0]+r[5]+r[10];
    if (trace>0) {
        float s=2*std::sqrt(1+trace);
        q={(r[6]-r[9])/s,(r[8]-r[2])/s,(r[1]-r[4])/s,s/4};
    } else {
        unsigned i=r[5]>r[0] ? 1 : 0;
        if (r[10]>r[5*i]) i=2;
        unsigned j=(i+1)%3,k=(i+2)%3;
        float s=2*std::sqrt(std::max(0.f,1+r[5*i]-r[5*j]-r[5*k]));
        if (!(s>0)) throw std::runtime_error("invalid bind rotation");
        q[i]=s/4;
        q[j]=(r[4*i+j]+r[4*j+i])/s;
        q[k]=(r[4*i+k]+r[4*k+i])/s;
        q[3]=(r[4*j+k]-r[4*k+j])/s;
    }
    q=normalized(q);
    return pose;
}

Matrix bind_local(const Model& model, size_t i) {
    Matrix world = inverse(model.bones[i].inverse_bind);
    int parent = model.bones[i].parent;
    return parent < 0 ? world : multiply(model.bones[parent].inverse_bind,world);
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

    // How a game material looks in glTF: base colour factor and see-through mode, plus the raw game values and
    // any extra texture layers in extras (glTF has no slot for them; the images are still in the file).
    struct Look { std::string alpha, factor, extras; };

    std::string primitive(const Mesh& mesh, int texture, bool skin, const Look& look = {}) {
        std::vector<Vec3> positions, normals;
        std::vector<std::array<float, 2>> uv, shoe_ids;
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
            if (texture >= 0 || mesh.shoe_side) uv.push_back(v.uv);
            if (mesh.shoe_side) shoe_ids.push_back({
                float(v.source_position % kShoeVertexGrid) / kShoeVertexGrid,
                float(v.source_position / kShoeVertexGrid) / kShoeVertexGrid
            });
            if (skin) {
                joints.push_back(v.joints);
                weights.push_back(v.weights);
            }
        }
        std::string material = "{\"doubleSided\":true,\"alphaMode\":\""
            + (look.alpha.empty() ? std::string(mesh.alpha) : look.alpha)
            + "\",\"pbrMetallicRoughness\":{\"metallicFactor\":0";
        if (!look.factor.empty()) material += ",\"baseColorFactor\":" + look.factor;
        if (texture >= 0) material += ",\"baseColorTexture\":{\"index\":" + std::to_string(texture) + "}";
        material += "}";
        if (!look.extras.empty()) material += ",\"extras\":" + look.extras;
        materials.push_back(material + "}");
        std::string result = "{\"attributes\":{\"POSITION\":" + attribute(positions, 5126, "VEC3",
            ",\"min\":" + numbers(min) + ",\"max\":" + numbers(max));
        result += ",\"NORMAL\":" + attribute(normals, 5126, "VEC3");
        if (!uv.empty()) result += ",\"TEXCOORD_0\":" + attribute(uv, 5126, "VEC2");
        if (!shoe_ids.empty()) result += ",\"TEXCOORD_1\":" + attribute(shoe_ids, 5126, "VEC2");
        if (skin) {
            result += ",\"JOINTS_0\":" + attribute(joints, 5123, "VEC4");
            result += ",\"WEIGHTS_0\":" + attribute(weights, 5126, "VEC4");
        }
        return result + "},\"material\":" + std::to_string(materials.size()-1) + "}";
    }

    std::string rig(const Model& model, std::vector<int>& roots, std::vector<std::string>& nodes, bool animated,
                    const std::vector<std::vector<int>>& variants) {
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
            Matrix local = bind_local(model,i);
            std::string node = "{\"name\":\"Joint " + std::to_string(i) + "\"";
            if (animated) {
                auto rest=local_pose(local);
                node += ",\"translation\":"+numbers(rest.translation)+",\"rotation\":"+numbers(rest.rotation)+
                        ",\"scale\":"+numbers(rest.scale);
            } else node += ",\"matrix\":" + numbers(local);
            children[i].insert(children[i].end(),variants[i].begin(),variants[i].end());
            if (!children[i].empty()) node += ",\"children\":" + numbers(children[i]);
            nodes.push_back(node + '}');
        }
        return ",\"skins\":[{\"joints\":" + numbers(joints) + ",\"inverseBindMatrices\":"
            + attribute(binds, 5126, "MAT4", {}, 0) + "}]";
    }

    std::string animation(const Model& model,const Motion& motion) {
        std::vector<std::string> samplers, channels;
        unsigned frames = unsigned(std::ceil((motion.last-motion.first)*2));
        std::vector<float> times;
        for (unsigned i=0;i<=frames;++i)
            times.push_back((motion.last-motion.first)*i/frames/motion.rate);
        std::string input = attribute(times,5126,"SCALAR",
            ",\"min\":[0],\"max\":"+numbers(std::array{times.back()}),0);
        for (unsigned joint=0;joint<model.bones.size();++joint) {
            std::vector<const MotionTrack*> tracks;
            unsigned mask=0;
            for (const auto& t:motion.tracks)
                if (t.joint==joint) { tracks.push_back(&t); mask|=t.mask; }
            if (tracks.empty()) continue;
            auto rest=local_pose(bind_local(model,joint));
            auto base_angles=model.bones[joint].euler;
            std::array<int,3> order{0,1,2}, trial=order;
            float score=-1;
            do {
                float match=std::abs(dot(rest.rotation,euler_rotation(base_angles,trial)));
                if (match>score+1e-5f) { score=match; order=trial; }
            } while (std::next_permutation(trial.begin(),trial.end()));
            Quat base=euler_rotation(base_angles,order);
            Quat correction=qmul(rest.rotation,{-base[0],-base[1],-base[2],base[3]});
            std::vector<Vec3> translations, scales;
            std::vector<Quat> rotations;
            for (float seconds:times) {
                float frame=motion.first+seconds*motion.rate;
                Vec3 translation=rest.translation, scale=rest.scale, angles=base_angles;
                Quat rotation{};
                bool has_quat=false;
                for (const auto* track:tracks) {
                    Quat value=track->at(frame);
                    if (track->mask==0x4000) { rotation=value; has_quat=true; continue; }
                    unsigned component=0;
                    for (unsigned axis=0;axis<3;++axis) {
                        if (track->mask&(0x100u<<axis)) translation[axis]=value[component++];
                        if (track->mask&(0x800u<<axis)) angles[axis]=value[component++];
                        if (track->mask&(0x8000u<<axis)) scale[axis]=value[component++];
                    }
                }
                if (!has_quat) rotation=normalized(qmul(correction,euler_rotation(angles,order)));
                if (!rotations.empty()&&dot(rotations.back(),rotation)<0)
                    for (auto& x:rotation) x=-x;
                translations.push_back(translation);
                scales.push_back(scale);
                rotations.push_back(rotation);
            }
            auto emit=[&](const char* path,const std::string& output){
                channels.push_back("{\"sampler\":"+std::to_string(samplers.size())+
                    ",\"target\":{\"node\":"+std::to_string(joint+1)+",\"path\":\""+path+"\"}}");
                samplers.push_back("{\"input\":"+input+",\"output\":"+output+",\"interpolation\":\"LINEAR\"}");
            };
            if (mask&0x700) emit("translation",attribute(translations,5126,"VEC3",{},0));
            if (mask&0x7800) emit("rotation",attribute(rotations,5126,"VEC4",{},0));
            if (mask&0x38000) emit("scale",attribute(scales,5126,"VEC3",{},0));
        }
        if (channels.empty()) throw std::runtime_error("motion has no supported bone channels");
        return ",\"animations\":[{\"name\":\"Racer motion\",\"channels\":"+array(channels)+
            ",\"samplers\":"+array(samplers)+"}]";
    }


    void save(const fs::path& file, const Model& model, bool skin, const Motion* motion = nullptr, bool show_selected = false) {
        std::vector<std::string> primitives, variant_nodes;
        std::array<std::vector<std::string>, 2> shoes;
        std::vector<std::vector<std::string>> by_bone(model.bones.size());
        std::vector<std::vector<int>> variant_children(model.bones.size());
        std::vector<std::string> gltf_meshes;
        std::vector<int> image_indices(model.textures.size(), -1);
        auto index_texture = [&](const Mesh& mesh) {
            if (mesh.texture < 0) return -1;
            int& idx = image_indices[mesh.texture];
            if (idx < 0) idx = int(image(model.textures[mesh.texture]));
            return idx;
        };
        auto look = [&](const Mesh& mesh) {
            Look out;
            if (mesh.material < 0 || size_t(mesh.material) >= model.materials.size()) return out;
            const Material& m = model.materials[mesh.material];
            // The game lights its materials at about 0.75 grey; scale so that level reads as white and colours
            // keep their hue (Shadow's teal lens 0, .59, .47 becomes 0, .78, .63).
            const float top = std::max({m.diffuse[0], m.diffuse[1], m.diffuse[2], 0.75f});
            std::array<float, 4> factor{m.diffuse[0]/top, m.diffuse[1]/top, m.diffuse[2]/top, m.alpha};
            if (factor != std::array<float, 4>{1, 1, 1, 1} || mesh.texture < 0) out.factor = numbers(factor);  // always on plain colours
            if (m.alpha < 1 && std::string_view(mesh.alpha) == "OPAQUE") out.alpha = "BLEND";
            auto scalar = [](float v) { std::string t = numbers(std::array<float, 1>{v}); return t.substr(1, t.size()-2); };
            std::string stages;
            for (size_t i = 0; i < m.stages.size(); ++i) {
                const auto& st = m.stages[i];
                int idx = -1;
                if (st.texture >= 0 && !model.textures[st.texture].rgba.empty()) {
                    int& slot = image_indices[st.texture];
                    if (slot < 0) slot = int(image(model.textures[st.texture]));
                    idx = slot;
                }
                char flags[16];
                snprintf(flags, sizeof flags, "0x%08X", unsigned(st.flags));
                stages += std::string(i ? "," : "") + "{\"flags\":\"" + flags + "\",\"texture\":" + std::to_string(idx) + "}";
            }
            out.extras = "{\"riders_material\":{\"ambient\":" + numbers(m.ambient) + ",\"diffuse\":" + numbers(m.diffuse)
                + ",\"specular\":" + numbers(m.specular) + ",\"power\":" + scalar(m.power)
                + ",\"alpha\":" + scalar(m.alpha) + ",\"stages\":[" + stages + "]}}";
            return out;
        };
        for (const auto& mesh : model.meshes) {
            if (mesh.vertices.empty()) continue;
            if (mesh.shoe_side) {
                shoes[mesh.shoe_side == 'R'].push_back(primitive(mesh,index_texture(mesh),false,look(mesh)));
            } else if (mesh.hidden && skin) {
                // Hand alternatives are rigid parts. In joint space they can
                // follow the rig and be hidden with ordinary glTF node scale.
                Mesh part = mesh;
                const Matrix& bind = model.bones[mesh.node].inverse_bind;
                for (auto& vertex : part.vertices) {
                    auto pos=vertex.position, normal=vertex.normal;
                    for (size_t k=0;k<3;++k) {
                        vertex.position[k]=bind[12+k]+bind[k]*pos[0]+bind[4+k]*pos[1]+bind[8+k]*pos[2];
                        vertex.normal[k]=bind[k]*normal[0]+bind[4+k]*normal[1]+bind[8+k]*normal[2];
                    }
                    float len=std::hypot(vertex.normal[0],vertex.normal[1],vertex.normal[2]);
                    if (len>0) for (auto& x:vertex.normal) x/=len;
                }
                by_bone[mesh.node].push_back(primitive(part,index_texture(mesh),false,look(mesh)));
            } else if (!mesh.hidden || show_selected) primitives.push_back(primitive(mesh,index_texture(mesh),skin,look(mesh)));
        }
        const bool shoe_pair = !shoes[0].empty() && !shoes[1].empty();
        if (primitives.empty() && !shoe_pair) throw std::runtime_error("selection has no drawable meshes");
        if (shoe_pair) {
            for (auto& shoe : shoes) gltf_meshes.push_back("{\"primitives\":"+array(shoe)+"}");
        } else gltf_meshes.push_back("{\"primitives\":"+array(primitives)+"}");
        for (size_t bone=0;bone<by_bone.size();++bone) {
            if (by_bone[bone].empty()) continue;
            const auto it=std::ranges::find_if(model.meshes,[&](const Mesh& m){return m.hidden && m.node==int(bone);});
            std::string name = it->hand_side ? std::string("hand_")+it->hand_side+"_pose_"+std::to_string(it->hand_pose)
                : "mesh_variant_"+std::to_string(bone);
            variant_children[bone].push_back(int(model.bones.size()+1+variant_nodes.size()));
            variant_nodes.push_back("{\"name\":\""+name+"\",\"mesh\":"+std::to_string(gltf_meshes.size())+
                                    ",\"scale\":[0,0,0],\"extras\":{\"defaultHidden\":true}}");
            gltf_meshes.push_back("{\"name\":\""+name+"\",\"primitives\":"+array(by_bone[bone])+"}");
        }
        std::vector<int> roots{0};
        std::vector<std::string> nodes{skin ? "{\"mesh\":0,\"skin\":0}" : "{\"mesh\":0}"};
        if (shoe_pair) {
            roots = {0,1};
            nodes = {"{\"name\":\"shoe_L\",\"mesh\":0}", "{\"name\":\"shoe_R\",\"mesh\":1}"};
        }
        std::string skin_json = skin ? rig(model,roots,nodes,motion!=nullptr,variant_children) : "";
        nodes.insert(nodes.end(),variant_nodes.begin(),variant_nodes.end());
        std::string json = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Riders Rebuilt\"},\"scene\":0,\"scenes\":[{\"nodes\":"
            + numbers(roots) + "}],\"nodes\":" + array(nodes) + skin_json
            + ",\"meshes\":" + array(gltf_meshes)
            + ",\"materials\":" + array(materials);
        if (motion) json += animation(model,*motion);
        if (!images.empty()) json += ",\"images\":" + array(images) + ",\"textures\":" + array(textures);
        while (binary.size() % 4) binary.push_back(0);
        json += ",\"bufferViews\":" + array(views) + ",\"accessors\":" + array(accessors)
              + ",\"buffers\":[{\"byteLength\":" + std::to_string(binary.size()) + "}]}";
        while (json.size() % 4) json += ' ';

        wchar_t temporary[MAX_PATH];
        if (!GetTempFileNameW(file.parent_path().c_str(), L"rrg", 0, temporary))
            throw std::runtime_error("could not stage GLB in the output folder");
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

fs::path local_directory(const fs::path& relative) {
    fs::path output;
    for (const auto& part : relative) {
        output /= part;
        if (!CreateDirectoryW(output.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)
            throw std::runtime_error("could not create output directory");
        DWORD attrs = GetFileAttributesW(output.c_str());
        if (attrs==INVALID_FILE_ATTRIBUTES || !(attrs&FILE_ATTRIBUTE_DIRECTORY) ||
            (attrs&FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("output must be a local directory");
    }
    return fs::absolute(output);
}

fs::path export_path(std::string_view value) {
    if (value=="build/modkit-test") return local_directory(L"build/modkit-test");
    if (!value.starts_with("Exports/") || !value.ends_with(".glb") || value.size()>220)
        throw std::runtime_error("expected a GLB path under Exports");
    fs::path relative{std::string(value)};
    unsigned count=0;
    bool animations=false;
    for (std::string_view piece=value; !piece.empty();) {
        size_t end=piece.find('/');
        std::string_view part=piece.substr(0,end);
        if (++count==2 && part!="Characters" && part!="Gear" && part!="Stages")
            throw std::runtime_error("invalid Exports category");
        if (count==2) animations=part=="Characters";
        if (part.empty() || part.size()>85 || part.front()=='.' || part.back()=='.' || part.back()==' ' ||
            part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-.'()")!=std::string_view::npos)
            throw std::runtime_error("invalid export filename");
        if (count==4 && (!animations || part!="animations"))
            throw std::runtime_error("invalid animation folder");
        if (end==std::string_view::npos) break;
        piece.remove_prefix(end+1);
    }
    if (count!=3 && count!=5) throw std::runtime_error("invalid Exports path depth");
    auto parent=local_directory(relative.parent_path());
    DWORD attrs=GetFileAttributesW((parent/relative.filename()).c_str());
    if (attrs!=INVALID_FILE_ATTRIBUTES && (attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
        throw std::runtime_error("export must be a regular file");
    return parent/relative.filename();
}

struct Selection {
    std::string asset;
    std::string suffix;
    int node = -1;
    bool exclude = false;
    bool edited_shoes = false;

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

    bool skinned() const { return suffix != "-gear" && suffix != "-shoes" && (node < 0 || exclude); }
};

Selection parse_selection(std::string_view asset) {
    Selection result;
    size_t hash = asset.find('#');
    if (asset == "sonics-shoes" || asset == "sonics-shoes-edited") {
        result.edited_shoes = asset == "sonics-shoes-edited";
        result.asset = "PS00";
        result.suffix = "-shoes";
        return result;
    }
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
    auto unpack = selection.edited_shoes ? modkit_unpack_with_mods : modkit_unpack;
    if (!unpack(disc, selection.asset.c_str(), &bytes, &size))
        throw std::runtime_error("could not unpack racer asset");
    std::span<const uint8_t> data(bytes, size);
    std::vector<uint8_t> edited;
    if (selection.edited_shoes) {
        edited.assign(data.begin(), data.end());
        if (modkit_apply_sonic_shoes(edited.data(), edited.size()) != 1)
            throw std::runtime_error("no compatible Sonic's Shoes replacement is active");
        data = edited;
    }
    Model model = read_racer_model(data);
    selection.resolve(model);
    if (selection.suffix == "-shoes") select_sonic_shoes(model);
    else std::erase_if(model.meshes, [&](const Mesh& mesh) { return !selection.includes(mesh); });
    read_racer_textures(data, model);
    return model;
}

Model load_stage(const char* disc,std::string_view stage) {
    const bool visuals = stage.ends_with("/visuals");
    if (visuals) stage.remove_suffix(8);
    if (stage.empty() || stage.size()>3 || stage.find_first_not_of("0123456789")!=std::string_view::npos)
        throw std::runtime_error("invalid stage ID");
    const uint8_t* data;
    size_t length;
    if (!modkit_unpack(disc,std::string(stage).c_str(),&data,&length))
        throw std::runtime_error("could not unpack stage archive");
    return visuals ? stage_visuals({{data,length}}) : stage_collision({{data,length}});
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
            if (size_t(sprite) < std::size(kGearSpriteNames))
                out << 'G' << digits[id/10] << digits[id%10] << kGearSpriteNames[sprite] << '\n';
        }
        return;
    }
}


void write_preview(std::ostream& out, const Model& model) {
    std::vector<int> remap(model.textures.size(), -1);
    uint32_t count = 0, textures = 0;
    for (const auto& mesh : model.meshes) {
        if (mesh.hidden) continue;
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
        if (mesh.hidden) continue;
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
            throw std::runtime_error("use SR_EXPORT=<asset>,build/modkit-test");
        fs::path output = export_path(asset.substr(comma+1));
        const bool scratch = asset.substr(comma+1)=="build/modkit-test";
        std::string_view target=asset.substr(0,comma);
        if (target.starts_with("stage/")) {
            auto stage=target.substr(6);
            auto model=load_stage(disc,stage);
            const bool visuals = stage.ends_with("/visuals");
            if (visuals) stage.remove_suffix(8);
            if (scratch) output/= "stage-"+std::string(stage)+(visuals ? "-visuals.glb" : "-collision.glb");
            Glb{}.save(output,model,false);
            return 0;
        }
        size_t at=target.find("#motion=");
        unsigned clip=0;
        char stance=0;
        if (at!=std::string_view::npos) {
            auto spec=target.substr(at+8);
            if (spec.size()<2 || std::string_view("BOPS").find(spec.front())==std::string_view::npos)
                throw std::runtime_error("use #motion=<B/O/P/S><clip index>");
            stance=spec.front();
            auto [end,error]=std::from_chars(spec.data()+1,spec.data()+spec.size(),clip);
            if (error!=std::errc{} || end!=spec.data()+spec.size())
                throw std::runtime_error("invalid motion clip index");
            target=target.substr(0,at);
        }
        auto selection = parse_selection(target);
        if (selection.edited_shoes && !scratch)
            throw std::runtime_error("shoe replacement checks require build/modkit-test");
        auto model = load_model(disc, selection);
        auto name = fs::path(selection.asset).filename().string();
        if (scratch) output /= name + selection.suffix + (selection.edited_shoes ? "-edited.glb" : ".glb");
        if (stance) {
            if (!selection.skinned() || name.size()!=4 || name.front()!='P')
                throw std::runtime_error("motion requires a racer model");
            std::string motion_asset=name.substr(0,2)+stance;
            const uint8_t* bytes;
            size_t length;
            if (!modkit_unpack(disc,motion_asset.c_str(),&bytes,&length))
                throw std::runtime_error("motion archive not found on disc");
            auto motion=read_motion({{bytes,length}},clip,model.bones.size());
            if (scratch) output=output.parent_path()/(name+"-motion-"+stance+std::to_string(clip)+".glb");
            Glb{}.save(output,model,true,&motion);
        } else Glb{}.save(output, model, selection.skinned(), nullptr, selection.node >= 0 && !selection.exclude);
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
        output = local_directory(L"build/modkit-test") / ("query-" + std::string(id) + ".bin");
        std::ofstream out(output, std::ios::binary | std::ios::trunc);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        std::string_view target = value.substr(0, comma);
        if (target == "catalog") {
            auto add = [](const char* name, void* context) {
                *static_cast<std::ostream*>(context) << name << '\n';
            };
            if (!modkit_catalog(disc, add, &out)) throw std::runtime_error("could not read the disc catalog");
            write_gear_names(disc, out);
        } else if (target.starts_with("stage/")) {
            write_preview(out,load_stage(disc,target.substr(6)));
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
