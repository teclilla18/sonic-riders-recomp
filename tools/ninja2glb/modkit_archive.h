#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace modkit {
struct Bytes {
    std::span<const uint8_t> data;

    Bytes sub(size_t at, size_t size) const {
        if (at > data.size() || size > data.size() - at) throw std::runtime_error("truncated archive data");
        return {data.subspan(at,size)};
    }
    uint8_t u8(size_t at) const { return sub(at,1).data[0]; }
    uint16_t u16(size_t at) const { return (u8(at)<<8) | u8(at+1); }
    uint32_t u32(size_t at) const { return (uint32_t(u16(at))<<16) | u16(at+2); }
    uint32_t le32(size_t at) const {
        return (uint32_t(u8(at+3))<<24) | (uint32_t(u8(at+2))<<16) | u8(at) | (u8(at+1)<<8);
    }
    float f32(size_t at) const { return std::bit_cast<float>(u32(at)); }
};

struct ArchivePart {
    unsigned group;
    unsigned slot;
    Bytes bytes;
};

inline std::vector<ArchivePart> archive_parts(Bytes file) {
    const size_t groups = file.u32(0);
    if (!groups || groups > 4096) throw std::runtime_error("invalid Riders archive group count");
    size_t index = (groups+7)&~size_t(3);
    size_t count = 0;
    for (size_t i=0;i<groups;++i) count += file.u8(4+i);
    const size_t offsets = index+4*groups;
    file.sub(offsets,4*count);
    std::vector<size_t> starts;
    starts.reserve(count+1);
    size_t previous = offsets+4*count;
    for(size_t i=0;i<count;++i) {
        size_t start = file.u32(offsets+4*i);
        if (!start) continue;
        if (start < previous || start >= file.data.size()) throw std::runtime_error("invalid Riders archive offset");
        starts.push_back(start);
        previous = start;
    }
    starts.push_back(file.data.size());
    std::vector<ArchivePart> parts;
    for(size_t g=0;g<groups;++g) {
        size_t first=file.u16(index+2*g), n=file.u8(4+g);
        unsigned type=file.u16(index+2*(groups+g));
        if (first+n>count) throw std::runtime_error("invalid Riders archive group");
        for(size_t i=0;i<n;++i) {
            size_t start=file.u32(offsets+4*(first+i));
            if (!start) continue;
            size_t end=*std::upper_bound(starts.begin(),starts.end(),start);
            parts.push_back({type,unsigned(i),file.sub(start,end-start)});
        }
    }
    return parts;
}
}
