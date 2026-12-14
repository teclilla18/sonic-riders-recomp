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
enum { SHOE_SOAP = 128 };
const ShoesAura* gear_soap_shoes(void);
const float (*gear_air_jets(unsigned side))[3];

/* Read static triangles and an embedded material from a self-contained GLB. */
int gear_icon_load_boost_aura(const char* path, ShoesAura* aura);
int gear_icon_render_shoe_glb(const char* path, const GearIconView* view, uint8_t* out, int w, int h);

enum { RS_BODY = 1, RS_FOOTWEAR = 2, RS_SKIN_JOINTS = 17 };
typedef struct {
    float pos[3], normal[3], uv[2], weight[4];
    uint8_t bone[4];
} RsVertex;
typedef struct {
    uint32_t count;
    RsVertex* vertices;
    uint8_t* rgba;
    int width, height;
} RsMesh;
const RsMesh* rs_skin_meshes(void);
int rs_skin_choice(uint32_t racer, int seat);
void gx_running_skin(const float* matrices, unsigned choice);
void gx_draw_running_skin(const float* matrices, unsigned choice);
