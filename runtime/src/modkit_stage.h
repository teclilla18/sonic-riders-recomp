#pragma once

#include "gear_icon.h"
#include "modkit_archive.h"
#include <cmath>
#include <cstdio>

namespace modkit {

inline Vec3 collision_point(Bytes file,size_t offset) {
    Vec3 point{file.f32(offset),file.f32(offset+4),file.f32(offset+8)};
    for (float v:point)
        if (!std::isfinite(v)||std::abs(v)>1e6f)
            throw std::runtime_error("invalid collision coordinate");
    return point;
}

inline void append_collision(Bytes file,Model& model) {
    unsigned nodes=file.u16(4);
    if (!nodes || nodes>4096) throw std::runtime_error("invalid stage collision section count");
    file.sub(8,48u*nodes);
    size_t total=0;
    for (unsigned i=0;i<nodes;++i) {
        size_t node=8+48*i;
        size_t strips=file.u32(node+16), vertices=file.u32(node+28), normals=file.u32(node+32);
        unsigned groups=file.u8(node+36);
        if (normals<vertices || (normals-vertices)%12)
            throw std::runtime_error("invalid stage collision vertex table");
        file.sub(vertices,normals-vertices);
        file.sub(strips,groups*4);
        unsigned count=unsigned((normals-vertices)/12);
        Mesh mesh{0,-1,"OPAQUE",false,{}};
        unsigned base=0;
        auto triangle=[&](unsigned a,unsigned b,unsigned c){
            if (std::max({a,b,c})>=count) throw std::runtime_error("invalid collision triangle");
            Vec3 x=collision_point(file,vertices+12*a);
            Vec3 y=collision_point(file,vertices+12*b);
            Vec3 z=collision_point(file,vertices+12*c);
            Vec3 d{y[0]-x[0],y[1]-x[1],y[2]-x[2]},e{z[0]-x[0],z[1]-x[1],z[2]-x[2]};
            Vec3 n{d[1]*e[2]-d[2]*e[1],d[2]*e[0]-d[0]*e[2],d[0]*e[1]-d[1]*e[0]};
            float len=std::hypot(n[0],n[1],n[2]);
            if (len<1e-8f) return;
            for (auto& v:n) v/=len;
            if (++total>160000) throw std::runtime_error("stage collision exceeds preview budget");
            for (auto point:{x,y,z}) mesh.vertices.push_back(Vertex{point,n,{}});
        };
        for (unsigned j=0;j<groups;++j) {
            unsigned mode=file.u16(strips+4*j), faces=file.u16(strips+4*j+2);
            if (mode) {
                for (unsigned k=0;k<faces;++k) triangle(base+k+(k&1),base+k+1-(k&1),base+k+2);
                base+=faces+2;
            } else {
                for (unsigned k=0;k<faces;++k) triangle(base+3*k,base+3*k+1,base+3*k+2);
                base+=faces+2;
            }
        }
        if (!mesh.vertices.empty()) model.meshes.push_back(std::move(mesh));
    }
}

inline Model stage_collision(Bytes archive) {
    Model model;
    for (const auto& part:archive_parts(archive))
        if (part.bytes.u32(0)==0x01010001 &&
            (part.group==110 || part.group==113 || part.group==114))
            append_collision(part.bytes,model);
    if (model.meshes.empty()) throw std::runtime_error("stage has no supported collision mesh");
    return model;
}

inline Model stage_visuals(Bytes archive) {
    Model result;
    size_t total=0, skipped=0;
    for (const auto& part:archive_parts(archive)) {
        if (!(part.group==103 || (part.group>=160 && part.group<=167)) ||
            part.bytes.u32(0)!=0x4e474946) continue;
        // This group also contains NN motion files. Only offer static objects.
        size_t cursor=8+part.bytes.le32(4);
        while (part.bytes.u32(cursor)!=0x4e474f42 && part.bytes.u32(cursor)!=0x4e454e44)
            cursor+=8+part.bytes.le32(cursor+4);
        if (part.bytes.u32(cursor)!=0x4e474f42) continue;
        try {
            auto piece=read_racer_model(part.bytes.data,true);
            for (auto& mesh:piece.meshes) {
                total+=mesh.vertices.size();
                if (total>450000) throw std::runtime_error("stage geometry exceeds preview budget");
                result.meshes.push_back(std::move(mesh));
            }
        } catch (const std::runtime_error& error) {
            if (total>450000) throw;
            ++skipped;
            fprintf(stderr,"[stage] visual section omitted: %s\n",error.what());
        }
    }
    if (result.meshes.empty()) throw std::runtime_error("stage has no supported visual geometry");
    if (skipped) fprintf(stderr,"[stage] %zu visual sections omitted\n",skipped);
    return result;
}

}
