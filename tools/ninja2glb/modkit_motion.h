#pragma once

#include "gear_icon.h"
#include "modkit_archive.h"
#include <array>
#include <cmath>

namespace modkit {
using Quat = std::array<float,4>;

inline float dot(Quat a, Quat b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3];
}

inline Quat normalized(Quat q) {
    float len = std::sqrt(dot(q,q));
    if (!std::isfinite(len) || len < 1e-8f) throw std::runtime_error("invalid motion quaternion");
    for (auto& x : q) x /= len;
    return q;
}

inline Quat qmul(Quat a, Quat b) {
    return {a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
            a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
            a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
            a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
}

inline Quat euler_rotation(Vec3 angles, const std::array<int,3>& order) {
    Quat out{0,0,0,1};
    for (int axis : order) {
        Quat step{0,0,0,std::cos(angles[axis]*.5f)};
        step[axis] = std::sin(angles[axis]*.5f);
        out = qmul(step,out);
    }
    return normalized(out);
}

struct MotionKey {
    float frame;
    Quat value;
};
struct MotionTrack {
    unsigned joint, mask, interpolation;
    std::vector<MotionKey> keys;

    Quat at(float frame) const {
        auto end = std::upper_bound(keys.begin(),keys.end(),frame,
            [](float f,const MotionKey& k){return f < k.frame;});
        if (end == keys.begin()) return end->value;
        const auto& a = end[-1];
        if (end == keys.end() || interpolation == 4) return a.value;
        Quat b = end->value, out{};
        float t = (frame-a.frame)/(end->frame-a.frame);
        if (mask == 0x4000) {
            if (dot(a.value,b) < 0) for (auto& x : b) x = -x;
            for (unsigned i=0;i<4;++i) out[i] = std::lerp(a.value[i],b[i],t);
            return normalized(out);
        }
        for (unsigned i=0;i<4;++i) {
            float delta = b[i]-a.value[i];
            if (mask&0x3800) delta = std::remainder(delta,6.28318530718f);
            out[i] = a.value[i]+delta*t;
        }
        return out;
    }
};
struct Motion {
    float first, last, rate;
    std::vector<MotionTrack> tracks;
};

inline Motion read_motion_file(Bytes file, size_t bones);
inline Motion read_motion(Bytes archive, unsigned clip, size_t bones) {
    Bytes file{};
    for (const auto& part : archive_parts(archive))
        if ((part.group == 10 || part.group == 20) && part.slot == clip && part.bytes.u32(0) == 0x4e474946)
            file = part.bytes;
    if (file.data.empty()) throw std::runtime_error("motion clip not found");
    return read_motion_file(file, bones);
}
// ninja2glb: one stand-alone Ninja motion file (.gnm: NGIF ... NGMO ... NEND)
inline Motion read_motion_file(Bytes file, size_t bones) {
    size_t base = 8+file.le32(4), cursor = base;
    while (file.u32(cursor) != 0x4e474d4f) {
        if (file.u32(cursor) == 0x4e454e44) throw std::runtime_error("clip has no NGMO chunk");
        cursor += 8+file.le32(cursor+4);
    }
    Bytes nn = file.sub(base,cursor+8+file.le32(cursor+4)-base);
    size_t head = file.u32(cursor+8);
    unsigned type = nn.u32(head), count = nn.u32(head+12);
    Motion motion{nn.f32(head+4), nn.f32(head+8),
                  (type&0x10000000) ? nn.f32(head+20) : 30.f, {}};
    if ((type&31)!=1 || !std::isfinite(motion.first) || !std::isfinite(motion.last) ||
        !(motion.last > motion.first) || motion.last-motion.first > 1200 ||
        !(motion.rate >= 1 && motion.rate <= 240) || count > 8192)
        throw std::runtime_error("unsupported node motion");
    size_t start = nn.u32(head+16);
    nn.sub(start,size_t(count)*40);
    for (unsigned i=0;i<count;++i) {
        size_t sub = start+40*i;
        unsigned flags = nn.u32(sub), mask = flags&0x3ff00, mode = nn.u32(sub+4)&0xffff;
        unsigned joint = nn.u32(sub+8), n = nn.u32(sub+28), stride = nn.u32(sub+32);
        size_t key = nn.u32(sub+36);
        if (!mask || !n) continue; // Visibility and event records do not describe bone transforms.
        unsigned axes = mask == 0x4000 ? 4 : std::popcount(mask);
        unsigned frame_size = (flags&3)==1 ? 4 : (flags&3)==2 ? 2 : 0;
        unsigned value_size = (flags&0x1c)==16 ? 2 : 4;
        if (joint >= bones || !frame_size || stride != frame_size+axes*value_size || n>8192 ||
            (mode!=2 && mode!=4 && mode!=512 && mode!=1024))
            throw std::runtime_error("unsupported NGMO key encoding");
        nn.sub(key,size_t(stride)*n);
        MotionTrack track{joint,mask,mode,{}};
        for (unsigned k=0;k<n;++k,key+=stride) {
            MotionKey v{};
            v.frame = frame_size==4 ? nn.f32(key) : int16_t(nn.u16(key));
            if (!std::isfinite(v.frame) || (k && v.frame<=track.keys.back().frame))
                throw std::runtime_error("invalid motion key times");
            for (unsigned j=0;j<axes;++j) {
                size_t at = key+frame_size+j*value_size;
                v.value[j] = value_size==2 ? int16_t(nn.u16(at))*(6.28318530718f/65536) :
                    (flags&0x1c)==8 ? int32_t(nn.u32(at))*(6.28318530718f/65536) : nn.f32(at);
                if (!std::isfinite(v.value[j])) throw std::runtime_error("invalid motion value");
            }
            if (mask==0x4000) v.value = normalized(v.value);
            track.keys.push_back(v);
        }
        motion.tracks.push_back(std::move(track));
    }
    return motion;
}
}
