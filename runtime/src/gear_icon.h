/* gear_icon.h: Extreme Gear pictures rendered at run time from a racer model in the player's own game data. */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    float yaw, pitch, roll;  /* degrees: turn about the up axis, tilt toward the camera, turn in the picture plane */
    float cut;               /* for automatic shoe extraction: fraction of the body height to keep */
    float dx, dz;            /* for automatic shoe extraction: stagger the shoe on the -x side */
    float fill;              /* fraction of the picture the model spans */
    float toe_in;            /* degrees to align the feet of a splayed bind pose */
    float ox, oy;            /* move the framed model right / down, as fractions of the picture */
    float ink;               /* outline width in output pixels (0: no line art) */
    float crease;            /* normals closer than this cosine draw a crease line (e.g. 0.5) */
    float shadow;            /* 0-1: a soft dark shadow under the model, a little below and to its right, as the
                              * game's own gear pictures have (0: none) */
} GearIconView;

/* Zero-based indices in the converted model's NGOB sub-object and mesh-set tables. */
typedef struct {
    uint16_t subobject, meshset;
} GearIconMesh;

/* Renders selected meshes from an unpacked model in guest memory into straight RGBA. A NULL selection and
 * zero count request automatic shoe extraction from a racer model. Explicit selections bypass the shoe cut
 * and stagger. Returns 1 on success; 0 leaves out clear. Nothing is changed in guest memory. */
int gear_icon_render(uint32_t ea, uint32_t size, const GearIconView* view,
                     const GearIconMesh* meshes, size_t mesh_count, uint8_t* out, int w, int h);

typedef struct {
    float pos[3], uv[2], normal[3];
} ShoesAuraVertex;

typedef struct {
    ShoesAuraVertex* vertices;
    uint32_t count;
    uint8_t* rgba;
    int width, height;
} ShoesAura;

const ShoesAura* gear_air_shoes(void);
enum { SHOE_SOAP = 128, SHOE_USUAL = 256 };  /* SHOE_USUAL with SHOE_SOAP: Sonic's usual shoes in the Soap Shoes' place */
const ShoesAura* gear_soap_shoes(void);
const ShoesAura* gear_usual_shoes(void);
const float (*gear_air_jets(unsigned side))[3];

/* Read static triangles and an embedded material from a self-contained GLB. */
int gear_icon_load_boost_aura(const char* path, ShoesAura* aura);
int gear_icon_render_shoe_glb(const char* path, const GearIconView* view, uint8_t* out, int w, int h);
/* any rigid GLB (an added gear's model), as it stands */
int gear_icon_render_glb(const char* path, const GearIconView* view, uint8_t* out, int w, int h);
void gear_icon_ahead(int shoe, const char* path, const GearIconView* view, int w, int h);  /* on the start-up helper: kept for the call above */

/* Optional local AJF1 sidecar, read once alongside the shoe assembly. */
typedef struct {
    uint32_t rate, count, start, end;
    int16_t* pcm;
} JetSample;
typedef struct {
    float axis[2][5][3], contact[2], toe[2], color[4][3], life[3];
    uint8_t mask[256 * 512];
    JetSample sound[3];
} JetProfile;
const JetProfile* gear_jet_profile(void);
enum { JET_PROFILE = 32, JET_GOLD = 64, JET_ONLY = 16 };  /* JET_ONLY: flames without the Air Shoe model (Sonic; blue, gold with JET_GOLD) */
/* Packed GX shoe mode: low byte flags, then intensity, contact puff and animation tick. */
void jet_audio_step(int seat, uint32_t step, float phase, float stride_delta, float gain, int skate, int boost);
int jet_audio_mix(int16_t* lr, unsigned frames, float volume);
int rs_soap_selected(uint32_t racer, int seat);  /* 1 the Soap Shoes, 2 Sonic's usual shoes, 0 neither */
