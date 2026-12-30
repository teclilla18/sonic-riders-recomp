// The game's containers, pictures and sounds.
#pragma once
#include "common.h"

namespace ex {
// ---- archives ----
bool is_packed(View file);
Buffer unpack(View file);  // header 80000001: LZ77, 8-bit distance and length, bits MSB first
struct Part { unsigned group, type, slot; size_t offset, size; };  // size 0: an empty slot
std::vector<Part> archive_parts(View file);  // empty when the file is not an archive

// ---- pictures (GVR) ----
struct Picture { unsigned w = 0, h = 0; Buffer rgba; };
struct TextureRef { std::string name; size_t offset, size; unsigned w, h, format, flags; };
std::vector<TextureRef> texture_set(View part);  // empty when the part is not a set of textures
Picture decode_texture(View gvrt);  // from "GVRT"
Picture decode_gx(View data, unsigned format, unsigned flags, unsigned w, unsigned h);
Buffer png(const Picture& p);
const char* texture_format_name(unsigned f);

// ---- sound ----
struct Sound { unsigned rate = 0, channels = 0; std::vector<int16_t> pcm; std::string note; };
Sound decode_adx(View file);
struct Named { std::string name; size_t offset, size; };
std::vector<Named> afs_files(View file);
struct BankSample { size_t offset, size; unsigned rate, kind; std::array<int16_t, 16> coef; };
std::vector<BankSample> bank_samples(View file);  // gcax DTPK sound banks
Sound decode_dsp(View data, const BankSample& s);
Buffer wav(const Sound& s);
}
