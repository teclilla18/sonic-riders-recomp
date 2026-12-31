#include "movie.h"

#include <algorithm>
#include <cmath>

#define PL_MPEG_IMPLEMENTATION
#define PLM_NO_STDIO
#include "riders_mpeg.h"  // pl_mpeg.h with the changes of tools/build_asset_explorer.py (patch_movie_decoder)

#ifdef _WIN32
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#endif

namespace ex {
MovieParts split_movie(View f) {
    MovieParts out;
    if (!f.is(0, "\0\0\1\xBA") && !(f.n > 4 && f.u32(0) == 0x1BA)) throw Bad("not a movie this app knows");
    int audio_id = -1, video_id = -1;
    for (size_t p = 0; p + 4 <= f.n;) {
        uint32_t code = f.u32(p);
        if (code >> 8 != 1) { ++p; continue; }  // resynchronise on damage
        unsigned id = code & 0xff;
        if (id == 0xB9) break;
        if (id == 0xBA) { p += (f.u8(p + 4) >> 6) == 1 ? 14 + (f.u8(p + 13) & 7) : 12; continue; }
        if (id < 0xBB || p + 6 > f.n) { p += 4; continue; }
        size_t len = f.u16(p + 4), q = p + 6, end = std::min(q + len, f.n);
        bool a = (id & 0xE0) == 0xC0, v = (id & 0xF0) == 0xE0;
        if (a || v) {
            while (q < end && f.p[q] == 0xff) ++q;
            if (q < end && f.p[q] >> 6 == 1) q += 2;
            if (q < end) { unsigned b = f.p[q]; q += b >> 4 == 2 ? 5 : b >> 4 == 3 ? 10 : 1; }
            int& want = a ? audio_id : video_id;
            if (want < 0) want = int(id);
            if (q < end && want == int(id)) { Buffer& b = a ? out.audio : out.video; b.insert(b.end(), f.p + q, f.p + end); }
        }
        p = end;
    }
    if (out.video.empty()) throw Bad("no picture stream in this movie");
    return out;
}

// The encoder notes finer block brightness in the stream: "IDCPREC", 0, "00000008", then the extra bits as eight digits.
int extra_dc_bits(const Buffer& video) {
    static const char tag[] = "IDCPREC";
    size_t n = std::min<size_t>(video.size(), 1 << 20);
    auto it = std::search(video.begin(), video.begin() + std::ptrdiff_t(n), tag, tag + 8);  // with its closing 0
    if (it == video.begin() + std::ptrdiff_t(n) || video.end() - it < 24) return 0;
    int v = it[23] - '0';
    return v >= 0 && v <= 3 ? v : 0;
}

void write_yuv(const fs::path& out, const Buffer& video, size_t max_frames) {
    plm_dc_extra_bits = extra_dc_bits(video);
    plm_video_t* d = plm_video_create_with_buffer(plm_buffer_create_with_memory(const_cast<uint8_t*>(video.data()), video.size(), 0), 1);
    FILE* f = fopen(out.string().c_str(), "wb");
    for (size_t i = 0; f && i < max_frames; ++i) {
        plm_frame_t* p = plm_video_decode(d);
        if (!p) break;
        for (auto* q : {&p->y, &p->cb, &p->cr}) {
            unsigned w = q == &p->y ? p->width : p->width / 2, h = q == &p->y ? p->height : p->height / 2;
            for (unsigned y = 0; y < h; ++y) fwrite(q->data + size_t(y) * q->width, 1, w, f);
        }
    }
    if (f) fclose(f);
    plm_video_destroy(d);
}

#ifdef _WIN32
namespace {
template <typename T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    operator T*() const { return p; }
};
void ok(HRESULT h, const char* what) { if (h == HRESULT_FROM_WIN32(ERROR_DISK_FULL)) throw DiskFull(); if (FAILED(h)) throw Bad(fmt("Windows could not %s (error %08lX)", what, (unsigned long)h)); }
// "N" editions of Windows may lack these DLLs; asking for them at run time lets the app start there all the same.
struct Api {
    HMODULE plat = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), rw = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
#define F(dll, name) decltype(&::name) name = dll ? reinterpret_cast<decltype(&::name)>(reinterpret_cast<void*>(GetProcAddress(dll, #name))) : nullptr
    F(plat, MFStartup); F(plat, MFShutdown); F(plat, MFCreateMemoryBuffer); F(plat, MFCreateSample); F(plat, MFCreateMediaType); F(plat, MFCreateAttributes);
    F(rw, MFCreateSinkWriterFromURL);
#undef F
    bool good() const { return MFStartup && MFShutdown && MFCreateMemoryBuffer && MFCreateSample && MFCreateMediaType && MFCreateAttributes && MFCreateSinkWriterFromURL; }
};
const Api& mf_api() { static const Api a; return a; }
struct Media {
    HRESULT com, mf;
    Media() { com = CoInitializeEx(nullptr, COINIT_MULTITHREADED); mf = mf_api().MFStartup(MF_VERSION, MFSTARTUP_LITE); }
    ~Media() { if (SUCCEEDED(mf)) mf_api().MFShutdown(); if (SUCCEEDED(com)) CoUninitialize(); }
};
void add(IMFSinkWriter* w, DWORD stream, const void* d, size_t n, LONGLONG t, LONGLONG dur) {
    Com<IMFMediaBuffer> b; Com<IMFSample> s;
    ok(mf_api().MFCreateMemoryBuffer(DWORD(n), &b), "make a movie buffer");
    BYTE* q;
    ok(b->Lock(&q, nullptr, nullptr), "make a movie buffer");
    std::memcpy(q, d, n);
    b->Unlock();
    b->SetCurrentLength(DWORD(n));
    ok(mf_api().MFCreateSample(&s), "make a movie frame");
    s->AddBuffer(b); s->SetSampleTime(t); s->SetSampleDuration(dur);
    ok(w->WriteSample(stream, s), "write the movie");
}
}  // namespace

bool can_write_mp4() { return mf_api().good(); }

void write_mp4(const fs::path& out, const Buffer& video, const Sound* sound, const std::function<bool()>& keep_going) {
    if (!can_write_mp4()) throw Bad("this Windows has no media pack, so there is no movie encoder");
    Media media;
    ok(media.mf, "start its movie encoder");
    plm_dc_extra_bits = extra_dc_bits(video);
    plm_buffer_t* buf = plm_buffer_create_with_memory(const_cast<uint8_t*>(video.data()), video.size(), 0);
    plm_video_t* dec = plm_video_create_with_buffer(buf, 1);
    struct Free { plm_video_t* d; ~Free() { plm_video_destroy(d); } } release{dec};
    int w = plm_video_get_width(dec), h = plm_video_get_height(dec);
    double rate = plm_video_get_framerate(dec);
    if (w < 16 || h < 16 || w > 1920 || h > 1088 || !(rate > 1)) throw Bad("the movie's picture stream can't be read");
    w &= ~1; h &= ~1;
    Com<IMFSinkWriter> sink; Com<IMFAttributes> at;
    mf_api().MFCreateAttributes(&at, 1);
    at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    ok(mf_api().MFCreateSinkWriterFromURL(out.c_str(), nullptr, at, &sink), "create the movie file");
    UINT32 num = UINT32(std::lround(rate * 1001)), den = 1001;
    if (std::abs(rate - std::lround(rate)) < .001) { num = UINT32(std::lround(rate)); den = 1; } else num = UINT32(std::lround(rate * 1.001)) * 1000;
    DWORD vs, as = 0;
    {
        Com<IMFMediaType> o, i;
        mf_api().MFCreateMediaType(&o); mf_api().MFCreateMediaType(&i);
        for (IMFMediaType* t : {o.p, i.p}) {
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            MFSetAttributeSize(t, MF_MT_FRAME_SIZE, UINT32(w), UINT32(h));
            MFSetAttributeRatio(t, MF_MT_FRAME_RATE, num, den);
            MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        }
        o->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        o->SetUINT32(MF_MT_AVG_BITRATE, UINT32(std::max(4000000, w * h * 26)));
        i->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        ok(sink->AddStream(o, &vs), "encode this movie");
        ok(sink->SetInputMediaType(vs, i, nullptr), "encode this movie");
    }
    bool with_sound = sound && !sound->pcm.empty() && (sound->channels == 1 || sound->channels == 2) && (sound->rate == 44100 || sound->rate == 48000);
    if (with_sound) {
        Com<IMFMediaType> o, i;
        mf_api().MFCreateMediaType(&o); mf_api().MFCreateMediaType(&i);
        for (IMFMediaType* t : {o.p, i.p}) {
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sound->rate);
            t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, sound->channels);
        }
        o->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        o->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
        i->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        i->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, sound->channels * 2);
        i->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, sound->channels * 2 * sound->rate);
        ok(sink->AddStream(o, &as), "encode this movie's sound");
        ok(sink->SetInputMediaType(as, i, nullptr), "encode this movie's sound");
    }
    ok(sink->BeginWriting(), "write the movie");
    Buffer nv(size_t(w) * h * 3 / 2);
    size_t frames = 0, played = 0;
    auto time_of = [&](size_t f) { return LONGLONG(double(f) * den / num * 1e7); };
    while (plm_frame_t* f = plm_video_decode(dec)) {
        if (frames % 16 == 0 && !keep_going()) throw Cancelled();
        for (int y = 0; y < h; ++y) std::memcpy(&nv[size_t(y) * w], f->y.data + size_t(y) * f->y.width, size_t(w));
        uint8_t* c = &nv[size_t(w) * h];
        for (int y = 0; y < h / 2; ++y)
            for (int x = 0; x < w / 2; ++x) { *c++ = f->cb.data[size_t(y) * f->cb.width + x]; *c++ = f->cr.data[size_t(y) * f->cr.width + x]; }
        add(sink, vs, nv.data(), nv.size(), time_of(frames), time_of(frames + 1) - time_of(frames));
        ++frames;
        if (with_sound) {
            size_t total = sound->pcm.size() / sound->channels, upto = std::min(total, size_t(double(frames) * den / num * sound->rate));
            if (upto > played) {
                add(sink, as, &sound->pcm[played * sound->channels], (upto - played) * sound->channels * 2, LONGLONG(double(played) / sound->rate * 1e7), LONGLONG(double(upto - played) / sound->rate * 1e7));
                played = upto;
            }
        }
    }
    if (!frames) throw Bad("the movie's picture stream can't be read");
    ok(sink->Finalize(), "finish the movie");
}
#else
bool can_write_mp4() { return false; }
void write_mp4(const fs::path&, const Buffer&, const Sound*, const std::function<bool()>&) { throw Bad("movies are only converted on Windows"); }
#endif
}
