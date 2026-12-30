#pragma once
#include <functional>

#include "formats.h"

namespace ex {
// CRI Sofdec (.SFD): an MPEG-1 program stream with MPEG-1 video and ADX sound.
struct MovieParts { Buffer video, audio; };
MovieParts split_movie(View file);
// Writes an .mp4 (H.264 + AAC) with Windows' own encoder. Throws Bad with the reason when that isn't possible
// (Windows N without the media pack, other systems). `keep_going` is asked now and then.
void write_mp4(const fs::path& out, const Buffer& video, const Sound* sound, const std::function<bool()>& keep_going);
bool can_write_mp4();
// for tests: the decoded pictures as raw planar YUV
void write_yuv(const fs::path& out, const Buffer& video, size_t max_frames);
}
