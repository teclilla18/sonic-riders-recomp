/* Added characters (route B, docs/notes/custom-characters.md): the racer is drawn from its own skinned glTF model with
 * its own clips instead of the game's model. Included by gx_render.c; runs on the render thread from the
 * GX_XF_CUSTOM_RACER pseudo-command (gx_fifo.c gx_custom_racer), so nothing here touches game memory.
 *
 * Files, in characters/<Name>/ (mods first, then the game folder; see custom_racer.c):
 *   character.glb   skinned model with its clips as named animations (tools/ninja2glb --clips)
 *   motion-map.ini  "<game animation id> = <clip name>" lines, plus "default = <clip name>"
 * A gear drawn with the racer: gear/<Gear>/gear.glb (rigid; placed with "offset = x y z" in the character's
 * motion-map.ini). Lighting is a fixed key + fill light in view space (first version; the game's own lights later). */
#include "third_party/cgltf.h"
#include "third_party/stb_image.h"

typedef struct { float t[3], r[4], s[3]; } CrTrs;
typedef struct { int node; int path; const float* in; const float* out; int n; } CrChannel;  /* path 0 t, 1 r, 2 s */
typedef struct { char name[48]; CrChannel* ch; int nch; float length; } CrAnim;
typedef struct {
    uint32_t first, count;  /* in the index list */
    int texture;            /* renderer texture id, -1 none */
    float color[4];
    int additive;           /* a glow: the game's material has only an ambient colour (drawn added, tinted by it) */
    int metal;              /* polished metal (cr_lit) */
    int unlit, burns;       /* its own colours without the stage's light; it is one of the parts on fire (burn_materials) */
    int material;           /* glTF material index (motion-map.ini "hide_materials") */
    int hidden;             /* alpha 0 in the game's material, or hidden by the character's settings */
} CrPrim;
typedef struct {
    int loaded;             /* 0 not tried, 1 ready, -1 failed */
    int nnodes, njoints, nverts, nidx;
    int* parent;            /* per node */
    CrTrs* rest;            /* per node */
    int* joint_node;        /* per joint */
    float (*inv_bind)[16];  /* per joint, column-major */
    float (*pos)[3], (*nrm)[3], (*uv)[2], (*w)[4];
    uint16_t (*j)[4];
    uint32_t* idx;
    CrPrim* prim; int nprim;
    CrAnim* anim; int nanim;
    /* motion map */
    int map_id[128]; int map_clip[128]; int map_ground[128]; float map_end[128]; int nmap; int default_clip;
    /* "follow = <own joint>:<base node> ...": the figure follows the base racer's live skeleton (the game animates the
     * base; each of our joints is carried by the base node it names) wherever the motion map names no clip */
    int follow[1024]; int nfollow; int follow_gear;
    int finger[2][5][3]; int nfinger;  /* "finger = <L|R> <0 thumb .. 4 little> <three joints>": they take the hand shape the game shows */
    int hand_joint[2];
    int embers;
    float size;  /* "size = <factor>": the whole figure that much larger or smaller, about its own origin */
    float burn;  /* "burn = <height>": its surface is on fire, flames that high grow out of it (cr_burn) */
    int burn_some;  /* "burn_materials = <material> ...": only those parts are, the rest keeps its own look */
    int ruffle_joint[32]; float ruffle_deg[32]; int nruffle;  /* "ruffle = <joint> <degrees>": hair, skirt ... blown about by the aura */
    int mouth_joint[16]; float mouth_move[16][3]; int nmouth;  /* "mouth = <joint> <x y z>": moved so far when she speaks loudest */
    unsigned char pin[1024];  /* "pin = <joint> ..." (with follow_bones = own): that joint stands where its base joint is,
                               * not where its own parent puts it (a neck that must meet a head the game draws) */
    int follow_own;         /* "follow_bones = own": only the base joints' turns are taken; the figure keeps its own bone lengths */  /* base node per joint (-1 = its parent's); the gear's base node */
    float bind_pos[1024][3];  /* our joints' places in the bind pose */
    /* "gesture<state> = <left shoulder> <left hand> <right shoulder> <right hand>" (own joints): while the racer is
     * in that state the figure holds the pose it had and thrusts both arms forward (a push), instead of the base's move */
    int gesture_state, gesture_state_b, gesture_joint[4];  /* two states may use the gesture (attack, pass-through boost) */
    float held[1024][16], held_gear[16]; int held_ok;
    float gear_offset[3];
    /* an item held in a state (motion-map.ini "item = <state> <joint> <scale> <x y z> <rx ry rz>", the model is
     * item.glb beside character.glb): drawn unlit on that joint while the racer is in that state (an attack's weapon) */
    float (*ipos)[3], (*inrm)[3], (*iuv)[2]; uint32_t* iidx; CrPrim* iprim; int inprim, inverts, inidx;
    int item_state, item_joint; float item_scale, item_off[3], item_rot[3];
    float card_offset[3], card_yaw;  /* card: the figure moved (model units) and turned about its up axis (degrees) */
    float card_scale;       /* Player Entry card: size of the figure (motion-map.ini "card_scale", default 1) */
    int gear_joint;         /* the joint that carries the gear (motion-map.ini "gear_joint"), -1 = the origin */
    float gear_low; int gear_low_set;  /* the gear model's lowest y (its underside) */
    /* gear (rigid) */
    float (*gpos)[3], (*gnrm)[3], (*guv)[2]; uint32_t* gidx; CrPrim* gprim; int gnprim, gnverts, gnidx;
    cgltf_data* data;
} CrModel;

static CrModel g_cr[8];  /* by racer */
static char g_cr_name[8][32], g_cr_gear[8][32];
static volatile unsigned char g_cr_dirty[8];  /* set by the game thread when a racer's character or gear changes */

#include "mech_pose.h"
static void cr_mat_trs(float m[16], const CrTrs* p) {  /* column-major T * R * S */
    float x = p->r[0], y = p->r[1], z = p->r[2], w = p->r[3];
    float r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
                  2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
                  2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
    for (int c = 0; c < 3; c++)
        for (int k = 0; k < 3; k++) m[c * 4 + k] = r[c * 3 + k] * p->s[c];
    m[3] = m[7] = m[11] = 0;
    m[12] = p->t[0]; m[13] = p->t[1]; m[14] = p->t[2]; m[15] = 1;
}
static void cr_mul(float o[16], const float a[16], const float b[16]) {
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++)
            t[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
    memcpy(o, t, sizeof t);
}

/* Files opened and pictures decoded ahead of time by char_slots.c's start-up thread (gx_custom_racer_preload): a figure
 * loaded at its first draw stopped the drawing, and the game waiting for it, for a tenth of a second on a PC and far
 * longer on a phone. The thread fills an entry and then publishes it; the drawing side takes each picture once. */
#define CR_PRE_MAX 24
#define CR_PRE_IMAGES 32
static struct { char path[600]; cgltf_data* d; int nimg; const cgltf_image* img[CR_PRE_IMAGES]; int w[CR_PRE_IMAGES], h[CR_PRE_IMAGES];
                unsigned char* px[CR_PRE_IMAGES]; } g_cr_pre[CR_PRE_MAX];
static _Atomic int g_cr_npre;
static unsigned char* cr_pre_image(const cgltf_image* im, int* w, int* h) {
    for (int i = 0, n = g_cr_npre; i < n; i++)
        for (int k = 0; k < g_cr_pre[i].nimg; k++)
            if (g_cr_pre[i].img[k] == im && g_cr_pre[i].px[k]) {
                unsigned char* px = g_cr_pre[i].px[k];
                g_cr_pre[i].px[k] = NULL;
                *w = g_cr_pre[i].w[k]; *h = g_cr_pre[i].h[k];
                return px;
            }
    return NULL;
}
static int cr_texture(const cgltf_texture_view* view) {
    if (!view || !view->texture || !view->texture->image || !view->texture->image->buffer_view) return -1;
    const cgltf_buffer_view* bv = view->texture->image->buffer_view;
    int w, h, ch;
    unsigned char* px = cr_pre_image(view->texture->image, &w, &h);
    if (!px) px = stbi_load_from_memory((const unsigned char*)bv->buffer->data + bv->offset, (int)bv->size, &w, &h, &ch, 4);
    if (!px) return -1;
    return gx_texture_from_rgba(w, h, px);  /* the texture keeps the pixels (gx_texture.c new_texture) */
}

/* every triangle primitive of the meshes attached to nodes, appended (rigid = no skin data) */
static int cr_read_meshes(cgltf_data* d, int skinned, float (**pos)[3], float (**nrm)[3], float (**uv)[2],
                          uint16_t (**jj)[4], float (**ww)[4], uint32_t** idx, CrPrim** prim, int* nprim, int* nverts,
                          int* nidx) {
    /* pieces that share one set of points share it here too: Silver's 31,000 for 15 pieces were read, moved and lit fifteen times (user,
     * 2026-12-29: "slows the game down") */
    struct { const cgltf_accessor* a[5]; int base; } sets[48];
    int nsets = 0;
    for (cgltf_size ni = 0; ni < d->nodes_count; ni++) {
        const cgltf_node* node = &d->nodes[ni];
        if (!node->mesh || (skinned && !node->skin)) continue;
        if (node->name && !strncmp(node->name, "mesh_variant", 12)) continue;  /* hidden hand shapes: later */
        float scale_check[16];
        cgltf_node_transform_local(node, scale_check);
        if (fabsf(scale_check[0]) + fabsf(scale_check[5]) + fabsf(scale_check[10]) < 1e-6f) continue;  /* hidden */
        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; pi++) {
            const cgltf_primitive* p = &node->mesh->primitives[pi];
            if (p->type != cgltf_primitive_type_triangles) continue;
            const cgltf_accessor *ap = NULL, *an = NULL, *at = NULL, *aj = NULL, *aw = NULL;
            for (cgltf_size a = 0; a < p->attributes_count; a++) {
                const cgltf_attribute* at_ = &p->attributes[a];
                if (at_->type == cgltf_attribute_type_position) ap = at_->data;
                else if (at_->type == cgltf_attribute_type_normal) an = at_->data;
                else if (at_->type == cgltf_attribute_type_texcoord && at_->index == 0) at = at_->data;
                else if (at_->type == cgltf_attribute_type_joints && at_->index == 0) aj = at_->data;
                else if (at_->type == cgltf_attribute_type_weights && at_->index == 0) aw = at_->data;
            }
            if (!ap || (skinned && (!aj || !aw))) continue;
            int base = *nverts, cnt = (int)ap->count, known = 0;
            for (int s = 0; s < nsets && !known; s++)
                if (sets[s].a[0] == ap && sets[s].a[1] == an && sets[s].a[2] == at && sets[s].a[3] == aj && sets[s].a[4] == aw) { base = sets[s].base; known = 1; }
            if (!known) {
            if (nsets < 48) { const cgltf_accessor* a[5] = {ap, an, at, aj, aw}; memcpy(sets[nsets].a, a, sizeof a); sets[nsets++].base = base; }
            *pos = realloc(*pos, sizeof **pos * (size_t)(base + cnt));
            *nrm = realloc(*nrm, sizeof **nrm * (size_t)(base + cnt));
            *uv = realloc(*uv, sizeof **uv * (size_t)(base + cnt));
            if (skinned) { *jj = realloc(*jj, sizeof **jj * (size_t)(base + cnt)); *ww = realloc(*ww, sizeof **ww * (size_t)(base + cnt)); }
            for (int v = 0; v < cnt; v++) {
                cgltf_accessor_read_float(ap, (cgltf_size)v, (*pos)[base + v], 3);
                float n3[3] = {0, 1, 0}, t2[2] = {0, 0};
                if (an) cgltf_accessor_read_float(an, (cgltf_size)v, n3, 3);
                if (at) cgltf_accessor_read_float(at, (cgltf_size)v, t2, 2);
                memcpy((*nrm)[base + v], n3, sizeof n3);
                memcpy((*uv)[base + v], t2, sizeof t2);
                if (skinned) {
                    cgltf_uint j4[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(aj, (cgltf_size)v, j4, 4);
                    for (int k = 0; k < 4; k++) (*jj)[base + v][k] = (uint16_t)j4[k];
                    cgltf_accessor_read_float(aw, (cgltf_size)v, (*ww)[base + v], 4);
                }
            }
            }
            int icnt = p->indices ? (int)p->indices->count : cnt;
            *idx = realloc(*idx, sizeof **idx * (size_t)(*nidx + icnt));
            for (int i = 0; i < icnt; i++)
                (*idx)[*nidx + i] = (uint32_t)base + (p->indices ? (uint32_t)cgltf_accessor_read_index(p->indices, (cgltf_size)i) : (uint32_t)i);
            *prim = realloc(*prim, sizeof **prim * (size_t)(*nprim + 1));
            CrPrim* cp = &(*prim)[(*nprim)++];
            cp->first = (uint32_t)*nidx; cp->count = (uint32_t)icnt;
            cp->texture = -1;
            cp->additive = cp->hidden = cp->burns = 0;
            cp->unlit = p->material && p->material->unlit;  /* KHR_materials_unlit: flames, not a surface in the light */
            cp->material = p->material ? (int)(p->material - d->materials) : -1;
            cp->color[0] = cp->color[1] = cp->color[2] = cp->color[3] = 1;
            if (p->material) {
                cp->texture = cr_texture(&p->material->pbr_metallic_roughness.base_color_texture);
                memcpy(cp->color, p->material->pbr_metallic_roughness.base_color_factor, sizeof cp->color);
                /* the exporter writes the game's colour scale (0.75 grey = white); diffuse 0 (glow, effects) shows
                 * as black in plain glTF: keep it visible until the game's own material model is used */
                if (cp->color[0] + cp->color[1] + cp->color[2] < 0.05f) {
                    /* the exporter keeps the game's material in extras.riders_material: diffuse 0 with an ambient
                     * colour is a glow (Psychic Wave's engines) */
                    float amb[3] = {1, 1, 1};
                    int ours = 0;  /* the extras name the game's material */
                    cgltf_size n = 0;
                    if (cgltf_copy_extras_json(d, &p->material->extras, NULL, &n) == cgltf_result_success && n) {
                        char* js = malloc(n + 1);
                        if (js && cgltf_copy_extras_json(d, &p->material->extras, js, &n) == cgltf_result_success) {
                            js[n] = 0;
                            const char* a = strstr(js, "\"ambient\":[");
                            if (a) sscanf(a + 11, "%f,%f,%f", &amb[0], &amb[1], &amb[2]);
                            ours = strstr(js, "riders_material") != NULL || a != NULL;
                        }
                        free(js);
                    }
                    /* a figure from elsewhere (no such extras): black is black (eyelashes, a nose) */
                    if (ours) {
                        memcpy(cp->color, amb, sizeof amb);
                        cp->additive = 1;
                        if (cp->color[3] <= 0.0f) cp->hidden = 1;  /* alpha 0: not shown (as in the game) */
                    }
                }
            }
            if (!known) *nverts = base + cnt;
            *nidx += icnt;
        }
    }
    return *nprim > 0;
}

static cgltf_data* cr_open(const char* path) {
    for (int i = 0, n = g_cr_npre; i < n; i++) if (!strcmp(g_cr_pre[i].path, path)) return g_cr_pre[i].d;  /* read only, shared */
    cgltf_options o;
    memset(&o, 0, sizeof o);
    cgltf_data* d = NULL;
    if (cgltf_parse_file(&o, path, &d) != cgltf_result_success) return NULL;
    if (cgltf_load_buffers(&o, d, path) != cgltf_result_success) { cgltf_free(d); return NULL; }
    return d;
}

/* A weak graphics chip takes the light copy of a figure, if its folder has one (tools/lighten_model.py): a player's frames skipped with Blaze
 * on Running Gear on an Adreno 610 (28,564 triangles, ten see-through layers of fur). SR_TEST_LIGHTMODEL=1 / 0: always / never. */
static void cr_model_path(char* out, size_t n, const char* dir) {
    int settings_gpu_is_weak(void);
    static int force = -2;
    if (force == -2) { const char* e = getenv("SR_TEST_LIGHTMODEL"); force = e && *e ? atoi(e) : -1; }
    if (force == 1 || (force < 0 && settings_gpu_is_weak())) {
        snprintf(out, n, "%s/character-light.glb", dir);
        FILE* f = fopen(out, "rb");
        if (f) { fclose(f); return; }
    }
    snprintf(out, n, "%s/character.glb", dir);
}

/* on the start-up thread: <kind>/<name>/<file> (kind characters or gear) */
void gx_custom_racer_preload(const char* kind, const char* name, const char* file) {
    int custom_racer_dir(const char* kind, const char* name, char* out, size_t n);
    char dir[512], path[600];
    const int n = g_cr_npre;
    if (n == CR_PRE_MAX || !custom_racer_dir(kind, name, dir, sizeof dir)) return;
    if (!strcmp(file, "character.glb")) cr_model_path(path, sizeof path, dir);
    else snprintf(path, sizeof path, "%s/%s", dir, file);
    cgltf_data* d = cr_open(path);
    if (!d) return;
    if (!d->skins_count) { cgltf_free(d); return; }
    for (int i = 0; i < n; i++) if (g_cr_pre[i].d == d) return;
    snprintf(g_cr_pre[n].path, sizeof g_cr_pre[n].path, "%s", path);
    g_cr_pre[n].d = d;
    int k = 0;
    for (cgltf_size i = 0; i < d->materials_count && k < CR_PRE_IMAGES; i++) {
        const cgltf_texture* t = d->materials[i].pbr_metallic_roughness.base_color_texture.texture;
        if (!t || !t->image || !t->image->buffer_view) continue;
        int seen = 0, ch;
        for (int q = 0; q < k; q++) seen |= g_cr_pre[n].img[q] == t->image;
        if (seen) continue;
        const cgltf_buffer_view* bv = t->image->buffer_view;
        g_cr_pre[n].px[k] = stbi_load_from_memory((const unsigned char*)bv->buffer->data + bv->offset, (int)bv->size, &g_cr_pre[n].w[k], &g_cr_pre[n].h[k], &ch, 4);
        if (g_cr_pre[n].px[k]) g_cr_pre[n].img[k++] = t->image;
    }
    g_cr_pre[n].nimg = k;
    g_cr_npre = n + 1;
}

/* "graft = <file> <their joint>:<ours>[,...] <size> <x> <y> <z> <materials it replaces, a,b,...>": a part of another figure worn on this one, e.g.
 * the head a player's own files hold. Its points that belong to the joints named are taken, sized about the first of them and put on our joint of
 * the first pair; without the file the figure keeps its own part (the materials named). Read last, when the figure itself is there. */
static void cr_graft(CrModel* m, const char* dir, const char* spec) {
    char file[128], pairs[128], hide[128] = "", path[700], base[600];
    float size = 1, at[3] = {0, 0, 0};
    int from[8], to[8], n = 0;
    if (sscanf(spec, "%127s %127s %f %f %f %f %127s", file, pairs, &size, &at[0], &at[1], &at[2], hide) < 6) return;
    for (char* t = strtok(pairs, ","); t && n < 8; t = strtok(NULL, ",")) if (sscanf(t, "%d:%d", &from[n], &to[n]) == 2 && from[n] >= 0 && to[n] >= 0 && to[n] < m->njoints && to[n] < 1024) n++;
    snprintf(base, sizeof base, "%s", dir);
    const char* name = file;
    if (!strncmp(name, "../", 3)) { char* cut = strrchr(base, '/'); if (!cut) return; *cut = 0; name += 3; }
    snprintf(path, sizeof path, "%s/%s", base, name);
    cgltf_data* d = n ? cr_open(path) : NULL;
    const cgltf_skin* skin = d && d->skins_count ? &d->skins[0] : NULL;
    if (!skin || !skin->inverse_bind_matrices || from[0] >= (int)skin->joints_count) { rt_log("[custom] graft %s: not there, the figure keeps its own part", path); return; }
    float q[16];
    cgltf_accessor_read_float(skin->inverse_bind_matrices, (cgltf_size)from[0], q, 16);
    float origin[3];  /* their joint in their bind pose: turns only, so -R^T t */
    for (int k = 0; k < 3; k++) origin[k] = -(q[k * 4] * q[12] + q[k * 4 + 1] * q[13] + q[k * 4 + 2] * q[14]);
    const int v0 = m->nverts, i0 = m->nidx, p0 = m->nprim;
    if (!cr_read_meshes(d, 1, &m->pos, &m->nrm, &m->uv, &m->j, &m->w, &m->idx, &m->prim, &m->nprim, &m->nverts, &m->nidx)) return;
    signed char* mine = malloc((size_t)(m->nverts - v0 + 1));
    if (!mine) { m->nprim = p0; m->nidx = i0; m->nverts = v0; return; }
    for (int v = v0; v < m->nverts; v++) {
        int best = 0, k = 0;
        for (int i = 1; i < 4; i++) if (m->w[v][i] > m->w[v][best]) best = i;
        while (k < n && from[k] != m->j[v][best]) k++;
        mine[v - v0] = (signed char)(k < n ? k : -1);
        for (int a = 0; a < 3; a++) m->pos[v][a] = m->bind_pos[to[0]][a] + at[a] + size * (m->pos[v][a] - origin[a]);
        for (int i = 0; i < 4; i++) { m->j[v][i] = (uint16_t)to[k < n ? k : 0]; m->w[v][i] = i ? 0.0f : 1.0f; }
    }
    int tris = 0;
    for (int p = p0; p < m->nprim; p++) {
        CrPrim* cp = &m->prim[p];
        uint32_t out = 0;
        for (uint32_t i = 0; i + 2 < cp->count; i += 3) {
            const uint32_t* t = &m->idx[cp->first + i];
            if (mine[t[0] - (uint32_t)v0] < 0 || mine[t[1] - (uint32_t)v0] < 0 || mine[t[2] - (uint32_t)v0] < 0) continue;
            const uint32_t a = t[0], b = t[1], c = t[2];
            m->idx[cp->first + out] = a; m->idx[cp->first + out + 1] = b; m->idx[cp->first + out + 2] = c;
            out += 3;
        }
        cp->count = out;
        if (!out) cp->hidden = 1;
        if (cp->additive) cp->hidden = 1;  /* the glow over a gem: not on our figure */
        cp->material = -1;
        if (cp->texture >= 0) cp->color[0] = cp->color[1] = cp->color[2] = 1.0f;  /* as bright as the figure's own pictures */
        tris += cp->hidden ? 0 : (int)out / 3;
    }
    free(mine);
    int* now = malloc(sizeof *now * (size_t)(m->nverts - v0 + 1));  /* only the points that are left: every one costs its turn in every picture */
    if (now) {
        int kept = v0;
        for (int v = v0; v < m->nverts; v++) now[v - v0] = -1;
        for (int p = p0; p < m->nprim; p++)
            for (uint32_t i = 0; i < m->prim[p].count; i++) now[m->idx[m->prim[p].first + i] - (uint32_t)v0] = m->prim[p].hidden ? now[m->idx[m->prim[p].first + i] - (uint32_t)v0] : 0;
        for (int v = v0; v < m->nverts; v++) {
            if (now[v - v0] < 0) continue;
            now[v - v0] = kept;
            if (kept != v) {
                memcpy(m->pos[kept], m->pos[v], sizeof m->pos[v]); memcpy(m->nrm[kept], m->nrm[v], sizeof m->nrm[v]); memcpy(m->uv[kept], m->uv[v], sizeof m->uv[v]);
                memcpy(m->j[kept], m->j[v], sizeof m->j[v]); memcpy(m->w[kept], m->w[v], sizeof m->w[v]);
            }
            kept++;
        }
        for (int p = p0; p < m->nprim; p++) {
            if (m->prim[p].hidden) { m->prim[p].count = 0; continue; }
            for (uint32_t i = 0; i < m->prim[p].count; i++) m->idx[m->prim[p].first + i] = (uint32_t)now[m->idx[m->prim[p].first + i] - (uint32_t)v0];
        }
        m->nverts = kept;
        free(now);
    }
    for (char* t = strtok(hide, ","); t && tris; t = strtok(NULL, ",")) for (int i = 0; i < p0; i++) if (m->prim[i].material == atoi(t)) m->prim[i].hidden = 1;
    rt_log("[custom] graft %s: %d triangles on joint %d", path, tris, to[0]);
}
static int cr_load(CrModel* m, unsigned racer) {
    char graft[512] = "";
    char path[600], dir[512], line[256];
    int custom_racer_dir(const char* kind, const char* name, char* out, size_t n);
    /* "running-shoes/<Name>/wings": what a racer wears on the Shoes, beside its clips */
    const int worn = !strncmp(g_cr_name[racer], "running-shoes/", 14);
    if (!custom_racer_dir(worn ? "running-shoes" : "characters", g_cr_name[racer] + (worn ? 14 : 0), dir, sizeof dir)) return 0;
    cr_model_path(path, sizeof path, dir);
    cgltf_data* d = cr_open(path);
    if (!d || !d->skins_count) { rt_log("[custom] %s: no skinned model", path); if (d) cgltf_free(d); return 0; }
    m->data = d;
    const cgltf_skin* skin = &d->skins[0];
    m->nnodes = (int)d->nodes_count;
    m->parent = calloc((size_t)m->nnodes, sizeof *m->parent);
    m->rest = calloc((size_t)m->nnodes, sizeof *m->rest);
    for (int i = 0; i < m->nnodes; i++) {
        const cgltf_node* n = &d->nodes[i];
        m->parent[i] = n->parent ? (int)(n->parent - d->nodes) : -1;
        CrTrs* r = &m->rest[i];
        float t[3] = {0, 0, 0}, q[4] = {0, 0, 0, 1}, s[3] = {1, 1, 1};
        if (n->has_translation) memcpy(t, n->translation, sizeof t);
        if (n->has_rotation) memcpy(q, n->rotation, sizeof q);
        if (n->has_scale) memcpy(s, n->scale, sizeof s);
        memcpy(r->t, t, sizeof t); memcpy(r->r, q, sizeof q); memcpy(r->s, s, sizeof s);
    }
    m->njoints = (int)skin->joints_count;
    m->joint_node = calloc((size_t)m->njoints, sizeof *m->joint_node);
    m->inv_bind = calloc((size_t)m->njoints, sizeof *m->inv_bind);
    for (int j = 0; j < m->njoints; j++) {
        m->joint_node[j] = (int)(skin->joints[j] - d->nodes);
        if (skin->inverse_bind_matrices) cgltf_accessor_read_float(skin->inverse_bind_matrices, (cgltf_size)j, m->inv_bind[j], 16);
        if (j < 1024) {  /* the joint's place in the bind pose: -R^-1 t of the inverse bind matrix (column-major) */
            const float* q = m->inv_bind[j];
            const float a[3] = {q[0], q[4], q[8]}, b[3] = {q[1], q[5], q[9]}, c[3] = {q[2], q[6], q[10]};
            const float co[3][3] = {{b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]},
                                    {c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0]},
                                    {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}};
            const float det = a[0] * co[0][0] + a[1] * co[0][1] + a[2] * co[0][2];
            for (int r = 0; r < 3; r++)
                m->bind_pos[j][r] = fabsf(det) > 1e-12f ? -(co[0][r] * q[12] + co[1][r] * q[13] + co[2][r] * q[14]) / det : 0;
        }
        else { memset(m->inv_bind[j], 0, 64); m->inv_bind[j][0] = m->inv_bind[j][5] = m->inv_bind[j][10] = m->inv_bind[j][15] = 1; }
    }
    if (!cr_read_meshes(d, 1, &m->pos, &m->nrm, &m->uv, &m->j, &m->w, &m->idx, &m->prim, &m->nprim, &m->nverts, &m->nidx)) {
        rt_log("[custom] %s: no skinned triangles", path);
        return 0;
    }
    m->nanim = (int)d->animations_count;
    m->anim = calloc((size_t)(m->nanim ? m->nanim : 1), sizeof *m->anim);
    for (int a = 0; a < m->nanim; a++) {
        const cgltf_animation* an = &d->animations[a];
        CrAnim* ca = &m->anim[a];
        snprintf(ca->name, sizeof ca->name, "%s", an->name ? an->name : "");
        ca->ch = calloc(an->channels_count ? an->channels_count : 1, sizeof *ca->ch);
        for (cgltf_size c = 0; c < an->channels_count; c++) {
            const cgltf_animation_channel* ch = &an->channels[c];
            if (!ch->target_node || !ch->sampler) continue;
            int path_kind = ch->target_path == cgltf_animation_path_type_translation ? 0
                          : ch->target_path == cgltf_animation_path_type_rotation ? 1
                          : ch->target_path == cgltf_animation_path_type_scale ? 2 : -1;
            if (path_kind < 0) continue;
            const cgltf_accessor* in = ch->sampler->input;
            const cgltf_accessor* out = ch->sampler->output;
            CrChannel* cc = &ca->ch[ca->nch++];
            cc->node = (int)(ch->target_node - d->nodes);
            cc->path = path_kind;
            cc->n = (int)in->count;
            float* fin = malloc(sizeof(float) * in->count);
            int comps = path_kind == 1 ? 4 : 3;
            float* fout = malloc(sizeof(float) * out->count * (size_t)comps);
            for (cgltf_size k = 0; k < in->count; k++) cgltf_accessor_read_float(in, k, &fin[k], 1);
            for (cgltf_size k = 0; k < out->count; k++) cgltf_accessor_read_float(out, k, &fout[k * (size_t)comps], (cgltf_size)comps);
            cc->in = fin; cc->out = fout;
            if (cc->n && fin[cc->n - 1] > ca->length) ca->length = fin[cc->n - 1];
        }
    }
    /* motion map */
    m->default_clip = m->nanim ? 0 : -1;
    m->gear_joint = -1;
    m->card_scale = 1.0f;
    snprintf(path, sizeof path, "%s/motion-map.ini", dir);
    FILE* f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        char key[32], val[512];
        if (line[0] == '#' || sscanf(line, " %31[^= ] = %511[^\r\n]", key, val) != 2) continue;
        int ground = 0;  /* "<id> = <clip>, ground": an on-foot clip, placed on the ground instead of the board */
        float end = 0;   /* "<id> = <clip>, end 40": plays once to that frame (60 a second) and holds there */
        char* comma = strchr(val, ',');
        if (comma && strcmp(key, "graft") && strcmp(key, "hide_materials") && strcmp(key, "offset") && strcmp(key, "card_offset")) {
            const char* e = strstr(comma, "end");
            ground = strstr(comma, "ground") != NULL;
            if (e && atoi(e + 3) > 0) end = (float)atoi(e + 3) / 60.0f;
            else if (strstr(comma, "once")) end = -1.0f;  /* "<id> = <clip>, once": plays once and holds its last frame */
            *comma = 0;
        }
        if (!strcmp(key, "offset")) { sscanf(val, "%f %f %f", &m->gear_offset[0], &m->gear_offset[1], &m->gear_offset[2]); continue; }
        if (!strcmp(key, "gear_joint")) { m->gear_joint = atoi(val); continue; }
        if (!strcmp(key, "follow_gear")) { m->follow_gear = atoi(val); continue; }
        if (!strncmp(key, "gesture", 7)) {
            if (sscanf(val, "%d %d %d %d", &m->gesture_joint[0], &m->gesture_joint[1], &m->gesture_joint[2], &m->gesture_joint[3]) == 4)
                { if (m->gesture_state && m->gesture_state != atoi(key + 7)) m->gesture_state_b = atoi(key + 7); else m->gesture_state = atoi(key + 7); }
            continue;
        }
        if (!strcmp(key, "follow_bones")) { m->follow_own = strstr(line, "own") != NULL; continue; }
        if (!strcmp(key, "finger")) {
            char sd = 0; int f = -1, a = -1, b = -1, c = -1, h = -1;
            if (sscanf(val, " %c %d %d %d %d %d", &sd, &f, &h, &a, &b, &c) == 6 && f >= 0 && f < 5 && h >= 0 && a >= 0 && b >= 0 && c >= 0 && h < 1024 && a < 1024 && b < 1024 && c < 1024) {
                int* t = m->finger[sd == 'R'][f]; t[0] = a; t[1] = b; t[2] = c; m->hand_joint[sd == 'R'] = h; m->nfinger++;
            }
            continue;
        }
        if (!strcmp(key, "ruffle")) {
            int jn; float dg;
            if (m->nruffle < 32 && sscanf(val, "%d %f", &jn, &dg) == 2 && jn >= 0 && jn < 1024) { m->ruffle_joint[m->nruffle] = jn; m->ruffle_deg[m->nruffle++] = dg; }
            continue;
        }
        if (!strcmp(key, "size")) { m->size = (float)atof(val); continue; }
        if (!strcmp(key, "graft")) { snprintf(graft, sizeof graft, "%s", val); continue; }
        if (!strcmp(key, "burn")) { m->burn = (float)atof(val); continue; }
        if (!strcmp(key, "burn_materials")) {
            m->burn_some = 1;
            for (char* t = strtok(val, " ,"); t; t = strtok(NULL, " ,"))
                for (int i = 0; i < m->nprim; i++) if (m->prim[i].material == atoi(t)) m->prim[i].burns = 1;
            continue;
        }
        if (!strcmp(key, "mouth")) {
            int jn; float v[3];
            if (m->nmouth < 16 && sscanf(val, "%d %f %f %f", &jn, &v[0], &v[1], &v[2]) == 4 && jn >= 0 && jn < 1024) { m->mouth_joint[m->nmouth] = jn; memcpy(m->mouth_move[m->nmouth++], v, sizeof v); }
            continue;
        }
        if (!strcmp(key, "pin")) {
            for (char* t = strtok(val, " \t"); t; t = strtok(NULL, " \t")) { int j = atoi(t); if (j >= 0 && j < 1024) m->pin[j] = 1; }
            continue;
        }
        if (!strcmp(key, "follow")) {  /* may be given on several lines */
            if (!m->nfollow) for (int j = 0; j < 1024; j++) m->follow[j] = -1;
            for (char* t = strtok(val, " ,"); t; t = strtok(NULL, " ,")) {
                int a, b;
                if (sscanf(t, "%d:%d", &a, &b) == 2 && a >= 0 && a < 1024 && b >= 0 && b < 160) { m->follow[a] = b; m->nfollow++; }
            }
            continue;
        }
        if (!strcmp(key, "card_offset")) { sscanf(val, "%f %f %f", &m->card_offset[0], &m->card_offset[1], &m->card_offset[2]); continue; }
        if (!strcmp(key, "card_yaw")) { m->card_yaw = (float)atof(val); continue; }
        if (!strcmp(key, "item")) {
            m->item_scale = 1.0f;
            if (sscanf(val, "%d %d %f %f %f %f %f %f %f", &m->item_state, &m->item_joint, &m->item_scale, &m->item_off[0],
                       &m->item_off[1], &m->item_off[2], &m->item_rot[0], &m->item_rot[1], &m->item_rot[2]) < 2) m->item_state = 0;
            continue;
        }
        if (!strcmp(key, "card_scale")) { m->card_scale = (float)atof(val); if (m->card_scale < 0.1f || m->card_scale > 10.0f) m->card_scale = 1.0f; continue; }
        if (!strcmp(key, "hide_materials")) {  /* parts the character does not show, by material index */
            for (char* t = strtok(val, " ,"); t; t = strtok(NULL, " ,"))
                for (int i = 0; i < m->nprim; i++) if (m->prim[i].material == atoi(t)) m->prim[i].hidden = 1;
            continue;
        }
        int clip = -1;
        for (int a = 0; a < m->nanim; a++) if (!strcmp(m->anim[a].name, val)) clip = a;
        if (clip < 0) { rt_log("[custom] %s: no clip named '%s'", path, val); continue; }
        if (!strcmp(key, "default")) m->default_clip = clip;
        else if (m->nmap < 128) { m->map_id[m->nmap] = !strcmp(key, "card") ? -1 : !strncmp(key, "state", 5) ? 1000 + atoi(key + 5) : atoi(key);  /* card: Player Entry */ m->map_ground[m->nmap] = ground; m->map_end[m->nmap] = end; m->map_clip[m->nmap++] = clip; }
    }
    if (f) fclose(f);
    if (graft[0]) cr_graft(m, dir, graft);
    if (m->item_state > 0) {
        snprintf(path, sizeof path, "%s/item.glb", dir);
        cgltf_data* it = cr_open(path);
        if (it && cr_read_meshes(it, 0, &m->ipos, &m->inrm, &m->iuv, NULL, NULL, &m->iidx, &m->iprim, &m->inprim, &m->inverts, &m->inidx))
            rt_log("[custom] %s: item for state %d on joint %d, %d triangles", g_cr_name[racer], m->item_state, m->item_joint, m->inidx / 3);
        else { rt_log("[custom] item %s: not loaded", path); m->inprim = 0; }
    }
    /* the gear */
    if (g_cr_gear[racer][0] && custom_racer_dir("gear", g_cr_gear[racer], dir, sizeof dir)) {
        snprintf(path, sizeof path, "%s/gear.glb", dir);
        cgltf_data* g = cr_open(path);
        if (g && cr_read_meshes(g, 0, &m->gpos, &m->gnrm, &m->guv, NULL, NULL, &m->gidx, &m->gprim, &m->gnprim, &m->gnverts, &m->gnidx))
            rt_log("[custom] gear %s: %d triangles", g_cr_gear[racer], m->gnidx / 3);
        else rt_log("[custom] gear %s: not loaded", path);
    }
    rt_log("[custom] %s: %d nodes, %d joints, %d points, %d triangles, %d clips, %d mapped game animations",
           g_cr_name[racer], m->nnodes, m->njoints, m->nverts, m->nidx / 3, m->nanim, m->nmap);
    return 1;
}

static void cr_sample(const CrChannel* c, float t, float* out) {
    int comps = c->path == 1 ? 4 : 3;
    if (c->n <= 1 || t <= c->in[0]) { memcpy(out, c->out, sizeof(float) * (size_t)comps); return; }
    if (t >= c->in[c->n - 1]) { memcpy(out, c->out + (size_t)(c->n - 1) * (size_t)comps, sizeof(float) * (size_t)comps); return; }
    int lo = 0, hi = c->n - 1;
    while (hi - lo > 1) { int mid = (lo + hi) / 2; if (c->in[mid] <= t) lo = mid; else hi = mid; }
    float u = (t - c->in[lo]) / (c->in[hi] - c->in[lo]);
    const float *a = c->out + (size_t)lo * (size_t)comps, *b = c->out + (size_t)hi * (size_t)comps;
    float sign = 1;
    if (comps == 4 && a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0) sign = -1;
    float len = 0;
    for (int k = 0; k < comps; k++) { out[k] = a[k] + (sign * b[k] - a[k]) * u; len += out[k] * out[k]; }
    if (comps == 4 && len > 0) { len = 1.0f / sqrtf(len); for (int k = 0; k < 4; k++) out[k] *= len; }
}

/* matrix: the racer's model-to-view transform (3x4 rows, as the boost aura gets it); time in seconds */
/* The stage's lighting at this point of the frame (the base racer's own draw has just set it): GX channel 0's ambient
 * colour and enabled lights, in eye space. cr_nlights < 0 = lighting is off or dark here: the fixed light is used. */
#define CR_GLOSS 0.3f  /* the strength of the game's racer materials' shine (their word 12) */
static int cr_metal;  /* this point is on polished metal (CrPrim.metal) */
static int cr_unlit;  /* this draw glows by itself (a held item): the texture's own colours */
static int cr_nlights = -1;
static float cr_amb[3], cr_ldir[8][3], cr_lcol[8][3];
/* Our figure is sent before the game's own draws of that racer, which set its lighting; what stands in the registers
 * then is often no light at all, and she came out flat and bright (user, 2026-12-24). The game's draws, although not
 * shown, leave their lights here for the racer's next frame. */
static struct { uint32_t cc, amb, lights[8 * 16]; int ok; } g_cr_light[8];
/* the racer whose custom figure was sent last and whose own draws by the game are still coming: 8 = none. Set back
 * when that racer's draw ends (the racer tag goes to 0, gx_fifo.c). Until 2026-12-25 it stayed, and only a hidden
 * model's draws (tag 2) were noted: a figure worn over the game's body or riding one of the game's gears (tag 1)
 * never got a light of its own and took what stood in the registers, the light of the racer drawn before it. With
 * that racer in Metal City's tunnel it stayed tunnel-dark out in the open (user's picture of a Story room). */
static unsigned g_cr_light_of = 8;
void gx_racer_draw_ended(void) { g_cr_light_of = 8; }
static void cr_light_note(void) {
    const uint32_t cc = g_gx.xf_reg[0x0E];
    if (!(cc & 2u) || !(((cc >> 2) & 15u) | ((cc >> 11) & 15u)) || g_cr_light_of >= 8) return;
    g_cr_light[g_cr_light_of].cc = cc; g_cr_light[g_cr_light_of].amb = g_gx.xf_reg[0x0A];
    memcpy(g_cr_light[g_cr_light_of].lights, &g_gx.xf_mem[0x600], sizeof g_cr_light[0].lights);
    g_cr_light[g_cr_light_of].ok = 1;
}
static void cr_stage_light(const float* tm) {
    const int noted = g_cr_light_of < 8 && g_cr_light[g_cr_light_of].ok;
    const uint32_t cc = noted ? g_cr_light[g_cr_light_of].cc : g_gx.xf_reg[0x0E], amb = noted ? g_cr_light[g_cr_light_of].amb : g_gx.xf_reg[0x0A];
    const uint32_t* const light_mem = noted ? g_cr_light[g_cr_light_of].lights : &g_gx.xf_mem[0x600];
    const uint32_t mask = ((cc >> 2) & 15u) | (((cc >> 11) & 15u) << 4);
    static int off = -1;
    if (off < 0) off = getenv("SR_CR_FIXEDLIGHT") != NULL;
    cr_nlights = -1;
    if (off || !(cc & 2u)) return;
    float peak = 0;
    /* at least the game's racers' own ambient (3B): the hidden body's materials may carry less */
    for (int k = 0; k < 3; k++) { cr_amb[k] = fmaxf((float)((amb >> (24 - 8 * k)) & 255) / 255.0f, 0.231f); peak = fmaxf(peak, cr_amb[k]); }
    int n = 0;
    for (int i = 0; i < 8; i++) {
        if (!(mask & (1u << i))) continue;
        float p[3];
        memcpy(p, &light_mem[i * 16 + 10], sizeof p);
        float d[3] = {p[0] - tm[3], p[1] - tm[7], p[2] - tm[11]};
        float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!(l > 1e-3f) || !isfinite(l)) continue;
        const uint32_t col = light_mem[i * 16 + 3];
        for (int k = 0; k < 3; k++) { cr_ldir[n][k] = d[k] / l; cr_lcol[n][k] = (float)((col >> (24 - 8 * k)) & 255) / 255.0f; peak = fmaxf(peak, cr_lcol[n][k]); }
        n++;
    }
    if (peak < 0.08f) return;
    cr_nlights = n;
    static int log = -1;
    if (log < 0) log = getenv("SR_CR_LIGHTLOG") != NULL;
    if (log) { static unsigned k; if (k++ % 600 == 0) rt_log("[crlight] noted %d chan %08X ambient %08X lights %d (first %.2f %.2f %.2f)", noted, cc, amb, n, n ? cr_lcol[0][0] : 0, n ? cr_lcol[0][1] : 0, n ? cr_lcol[0][2] : 0); }
}
/* A point's colour in that light; n: its normal in eye space, any length */
static void cr_lit(const float n[3], const float color[3], float out[3]) {
    const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    /* key light from the upper front left in view space, plus fill */
    const float d = l > 0 ? (n[0] * -0.35f + n[1] * 0.6f + n[2] * 0.72f) / l : 0, shade = 0.55f + 0.5f * (d > 0 ? d : 0);
    if (cr_nlights < 0) { for (int k = 0; k < 3; k++) out[k] = fminf(1.0f, color[k] * shade); return; }
    /* the stage's own lights, as the game's racers get them */
    float c3[3] = {cr_amb[0], cr_amb[1], cr_amb[2]}, gloss = 0;
    for (int i = 0; i < cr_nlights; i++) {
        const float dd = l > 0 ? (n[0] * cr_ldir[i][0] + n[1] * cr_ldir[i][1] + n[2] * cr_ldir[i][2]) / l : 0;
        if (!(dd > 0)) continue;
        /* the soft shine of the game's racer materials: halfway between the light and the eye */
        const float h[3] = {cr_ldir[i][0], cr_ldir[i][1], cr_ldir[i][2] + 1.0f}, hl = sqrtf(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
        float nh = hl > 1e-4f ? (n[0] * h[0] + n[1] * h[1] + n[2] * h[2]) / (l * hl) : 0;
        if (nh > 0) { nh *= nh; nh *= nh; gloss += CR_GLOSS * nh * nh * fmaxf(cr_lcol[i][0], fmaxf(cr_lcol[i][1], cr_lcol[i][2])); }
        /* 0.753: the diffuse colour of the game's own racer materials (C0C0C0); at full strength our
         * figures were brighter and flatter than the racers beside them (user, 2026-12-24) */
        for (int k = 0; k < 3; k++) c3[k] += 0.753f * cr_lcol[i][k] * dd;
    }
    if (cr_metal && l > 0) {
        /* Metal (user, 2026-12-30: his model looks as if light and shade did not touch it; at racers' strength every part of the gold was at its
         * brightest): dark where it turns away, the sky on what looks up, a narrow glint and a bright edge, all in the light's colour. */
        const float up = n[1] / l, face = fabsf(n[2]) / l, sky = 0.5f + 0.5f * up, edge = powf(1.0f - fminf(face, 1.0f), 3.0f);
        float glint = 0, sun[3] = {0, 0, 0};
        for (int i = 0; i < cr_nlights; i++) {
            const float dd = (n[0] * cr_ldir[i][0] + n[1] * cr_ldir[i][1] + n[2] * cr_ldir[i][2]) / l, h[3] = {cr_ldir[i][0], cr_ldir[i][1], cr_ldir[i][2] + 1.0f},
                        hl = sqrtf(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]), nh = hl > 1e-4f ? (n[0] * h[0] + n[1] * h[1] + n[2] * h[2]) / (l * hl) : 0;
            const float s = nh > 0 ? powf(nh, 22.0f) : 0;
            for (int k = 0; k < 3; k++) { if (dd > 0) sun[k] += 0.62f * cr_lcol[i][k] * dd; }
            glint += s * fmaxf(cr_lcol[i][0], fmaxf(cr_lcol[i][1], cr_lcol[i][2]));
        }
        const float bright = (cr_amb[0] + cr_amb[1] + cr_amb[2]) / 3.0f + 0.35f * (sun[0] + sun[1] + sun[2]);
        for (int k = 0; k < 3; k++) {
            const float c = cr_amb[k] * (0.45f + 0.75f * sky) + sun[k] * (0.55f + 0.45f * sky);
            out[k] = fminf(3.0f, color[k] * (fminf(1.05f, c) + 0.30f * edge * bright) + 1.5f * fminf(glint, 1.0f) * (k == 2 ? 0.75f : 1.0f));  /* times the picture's own colour, which is dark */
        }
        return;
    }
    /* a little of the fixed light stays, so the unlit side keeps its shape as on the game's models */
    for (int k = 0; k < 3; k++) out[k] = fminf(1.3f, color[k] * fminf(1.0f, c3[k] * (0.8f + 0.2f * shade)) + fminf(gloss, 0.3f));
}
/* Shoes worn on the game's own body (gx_draw_air_shoe): the light of that racer; 0 = the stage has none here */
static int cr_shoe_light(unsigned seat, const float* tm) {
    if (seat >= 8u) return 0;
    g_cr_light_of = seat;
    cr_stage_light(tm);
    return cr_nlights >= 0;
}
/* A model's points are shared by its triangles: each is moved, lit and sent once per part and the index list names it
 * again. Every corner used to be a point of its own: Blaze's Running Shoes model is 16,000 points and 85,692 corners, 13 MB
 * of vertices a picture, which a Switch felt on every frame and which filled its vertex buffer in split screen (user,
 * 2026-12-26). SR_CR_NOSHARE=1 (tests): as before. */
static uint32_t *g_cr_share_at, *g_cr_share_ix, g_cr_share_cap, g_cr_share_n;
static int g_cr_noshare = -1;
static void cr_share_begin(void) {
    if (g_cr_noshare < 0) g_cr_noshare = getenv("SR_CR_NOSHARE") != NULL;
    if (!++g_cr_share_n) { if (g_cr_share_cap) memset(g_cr_share_at, 0, sizeof *g_cr_share_at * g_cr_share_cap); g_cr_share_n = 1; }
}
/* 1: point v of this part is in the frame already, and its index was added */
static int cr_shared(GxFrame* f, uint32_t v) {
    if (g_cr_noshare > 0) { f->idx[f->nidx++] = f->nverts; return 0; }
    if (v >= g_cr_share_cap) {
        const uint32_t cap = v + 4096u;
        uint32_t* a = realloc(g_cr_share_at, sizeof *a * cap);
        if (a) g_cr_share_at = a;
        uint32_t* x = realloc(g_cr_share_ix, sizeof *x * cap);
        if (x) g_cr_share_ix = x;
        if (!a || !x) { f->idx[f->nidx++] = f->nverts; return 0; }
        memset(g_cr_share_at + g_cr_share_cap, 0, sizeof *a * (cap - g_cr_share_cap));
        g_cr_share_cap = cap;
    }
    if (g_cr_share_at[v] == g_cr_share_n) { f->idx[f->nidx++] = g_cr_share_ix[v]; return 1; }
    g_cr_share_at[v] = g_cr_share_n;
    f->idx[f->nidx++] = g_cr_share_ix[v] = f->nverts;
    return 0;
}

static void cr_emit(GxFrame* f, const float (*pos)[3], const float (*nrm)[3], const float (*uv)[2], const uint32_t* idx,
                    const CrPrim* prims, int nprim, const uint32_t* transform) {
    float tm[12];
    memcpy(tm, transform, sizeof tm);
    cr_stage_light(tm);
    for (int p = 0; p < nprim; p++) {
        const CrPrim* cp = &prims[p];
        if (cp->hidden) continue;
        if (f->nverts + cp->count > f->cap_verts) gx_decode_sync();
        f->verts = grow(f->verts, &f->cap_verts, f->nverts + cp->count, sizeof *f->verts);
        f->idx = grow(f->idx, &f->cap_idx, f->nidx + cp->count, sizeof *f->idx);
        uint32_t first = f->nidx;
        cr_share_begin();
        for (uint32_t i = 0; i < cp->count; i++) {
            uint32_t v = idx[cp->first + i];
            if (cr_shared(f, v)) continue;
            GxVertex* out = &f->verts[f->nverts++];
            memset(out, 0, sizeof *out);
            memcpy(out->pos, pos[v], sizeof pos[v]);
            memcpy(out->tex[0], uv[v], sizeof uv[v]);
            float n[3];
            for (int r = 0; r < 3; r++) n[r] = tm[r * 4] * nrm[v][0] + tm[r * 4 + 1] * nrm[v][1] + tm[r * 4 + 2] * nrm[v][2];
            if (cr_unlit || cp->unlit) for (int k = 0; k < 3; k++) out->col[0][k] = cp->color[k];
            else { cr_metal = cp->metal; cr_lit(n, cp->color, out->col[0]); cr_metal = 0; }
            out->col[0][3] = cp->color[3];
        }
        /* like aura_submit's opaque textured path, plus the alpha test Ninja models rely on: texels with alpha
         * below 64 are cut out (the quill and fur edges; their colour is black in the textures) */
        const uint32_t saved_f3 = g_gx.bp[0xF3];
        g_cr_alpha_test = !cp->additive;
        aura_submit(f, transform, first, cp->texture, !cp->additive);  /* additive: aura_submit's glow blend */
        g_cr_alpha_test = 0;
        g_gx.bp[0xF3] = saved_f3;
    }
}

/* A gear alone, for a racer whose character is the game's own model (custom_racer.c custom_gear_send): the rigid
 * meshes of gear/<Name>/gear.glb at the matrix given (model-to-view, 3x4 rows). Kept apart from the character models. */
static char g_cg_name[8][32];
static volatile unsigned char g_cg_dirty[8];
static struct { int loaded; float (*pos)[3], (*nrm)[3], (*uv)[2]; uint32_t* idx; CrPrim* prim; int nprim, nverts, nidx;
                float fork[6], wheel[2][3]; int parts; Mech* mech; } g_cg[8];  /* a bike (parts.txt): material 1 turns with the fork, 2 and 3 are the wheels */

void gx_custom_gear_set(unsigned racer, const char* gear) {
    if (racer >= 8) return;
    snprintf(g_cg_name[racer], sizeof g_cg_name[racer], "%s", gear ? gear : "");
    g_cg_dirty[racer] = 1;
}

/* m = m * (a turn by `angle` about the line through p along d) */
static void cr_turn_about(float m[12], const float p[3], const float d[3], float angle) {
    const float c = cosf(angle), s = sinf(angle), k = 1.0f - c, x = d[0], y = d[1], z = d[2];
    const float r[3][3] = {{c + x * x * k, x * y * k - z * s, x * z * k + y * s}, {y * x * k + z * s, c + y * y * k, y * z * k - x * s}, {z * x * k - y * s, z * y * k + x * s, c + z * z * k}};
    float o[12];
    for (int i = 0; i < 3; i++) {
        o[4 * i + 3] = m[4 * i + 3];
        for (int j = 0; j < 3; j++) {
            o[4 * i + j] = m[4 * i] * r[0][j] + m[4 * i + 1] * r[1][j] + m[4 * i + 2] * r[2][j];
            o[4 * i + 3] += (m[4 * i + j] - o[4 * i + j]) * p[j];
        }
    }
    memcpy(m, o, sizeof o);
}
static void cr_draw_gear_only(const uint32_t* mtx, unsigned racer, const uint32_t* turn) {
    int custom_racer_dir(const char* kind, const char* name, char* out, size_t n);
    if (g_cg_dirty[racer]) { g_cg_dirty[racer] = 0; memset(&g_cg[racer], 0, sizeof g_cg[racer]); }
    if (!g_cg_name[racer][0]) return;
    if (!g_cg[racer].loaded) {
        char dir[512], path[600];
        g_cg[racer].loaded = -1;
        if (custom_racer_dir("gear", g_cg_name[racer], dir, sizeof dir)) {
            snprintf(path, sizeof path, "%s/gear.glb", dir);
            cgltf_data* g = cr_open(path);
            if (g && cr_read_meshes(g, 0, &g_cg[racer].pos, &g_cg[racer].nrm, &g_cg[racer].uv, NULL, NULL, &g_cg[racer].idx,
                                    &g_cg[racer].prim, &g_cg[racer].nprim, &g_cg[racer].nverts, &g_cg[racer].nidx)) {
                g_cg[racer].loaded = 1;
                rt_log("[custom] gear %s alone (racer %u): %d triangles", g_cg_name[racer], racer, g_cg[racer].nidx / 3);
                snprintf(path, sizeof path, "%s/parts.txt", dir);
                FILE* pf = fopen(path, "r");
                char line[160];
                int got = 0;
                while (pf && fgets(line, sizeof line, pf)) {
                    float* o = g_cg[racer].fork;
                    got += sscanf(line, "fork %f %f %f %f %f %f", o, o + 1, o + 2, o + 3, o + 4, o + 5) == 6;
                    for (int w = 0; w < 2; w++) { o = g_cg[racer].wheel[w]; got += sscanf(line, w ? "rear %f %f %f" : "front %f %f %f", o, o + 1, o + 2) == 3; }
                }
                if (pf) fclose(pf);
                g_cg[racer].parts = got == 3;
                g_cg[racer].mech = mech_load(dir);
            } else rt_log("[custom] gear %s: not loaded", path);
        }
    }
    if (g_cg[racer].loaded != 1) return;
    g_cr_light_of = racer;  /* the light the game gives this racer (until its draw ends) */
    const uint32_t tag = g_gx.xf_reg[GX_XR_RACER];
    g_gx.xf_reg[GX_XR_RACER] = 0;
    float by[2] = {0, 0};
    if (turn) memcpy(by, turn, sizeof by);
    if (g_cg[racer].mech) {                                 /* Tails' Cyclone: each part by its own motion */
        MechIn in = {.fold = 1.0f};
        float at[MECH_ROWS][12];
        if (turn) memcpy(&in, turn, sizeof in);
        mech_pose(g_cg[racer].mech, &in, at);
        for (int p = 0; p < g_cg[racer].nprim; p++) {
            const int mat = g_cg[racer].prim[p].material;
            float v[12], m[12];
            if (mat < 0 || mat >= MECH_MATS) continue;
            const float* a = at[g_cg[racer].mech->owner[mat]];
            memcpy(v, mtx, sizeof v);
            for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) m[4 * r + c] = v[4 * r] * a[c] + v[4 * r + 1] * a[4 + c] + v[4 * r + 2] * a[8 + c] + (c == 3 ? v[4 * r + 3] : 0.0f);
            cr_emit(frame(), (const float (*)[3])g_cg[racer].pos, (const float (*)[3])g_cg[racer].nrm, (const float (*)[2])g_cg[racer].uv,
                    g_cg[racer].idx, &g_cg[racer].prim[p], 1, (const uint32_t*)m);
        }
    } else if (turn && g_cg[racer].parts) {
        static const float across[3] = {1, 0, 0};
        for (int p = 0; p < g_cg[racer].nprim; p++) {
            float m[12];
            const int part = g_cg[racer].prim[p].material;
            memcpy(m, mtx, sizeof m);
            if (part == 1 || part == 2) cr_turn_about(m, g_cg[racer].fork, g_cg[racer].fork + 3, by[1]);
            if (part == 2 || part == 3) cr_turn_about(m, g_cg[racer].wheel[part - 2], across, by[0]);
            cr_emit(frame(), (const float (*)[3])g_cg[racer].pos, (const float (*)[3])g_cg[racer].nrm, (const float (*)[2])g_cg[racer].uv,
                    g_cg[racer].idx, &g_cg[racer].prim[p], 1, (const uint32_t*)m);
        }
    } else
    cr_emit(frame(), (const float (*)[3])g_cg[racer].pos, (const float (*)[3])g_cg[racer].nrm, (const float (*)[2])g_cg[racer].uv,
            g_cg[racer].idx, g_cg[racer].prim, g_cg[racer].nprim, mtx);
    g_gx.xf_reg[GX_XR_RACER] = tag;
}

/* one clip's pose into out (rest, then its channels) at the game's own clock for it (phase: seconds, below 0 = not
 * known: `time`); looping, or held at the map's "end" */
static void cr_pose(const CrModel* m, int clip, float time, float phase, float hold, CrTrs* out) {
    memcpy(out, m->rest, sizeof *out * (size_t)m->nnodes);
    if (clip < 0) return;
    const CrAnim* a = &m->anim[clip];
    if (phase >= 0) time = phase;
    float t = a->length > 0 ? fmodf(time, a->length) : 0;
    if (hold > 0) { t = time < hold ? time : hold; if (t > a->length) t = a->length; }
    else if (hold < 0) t = time < a->length ? time : a->length;
    /* a looping clip whose last pose is not its first would jump at the loop: its last part eases into the first pose
     * (a clip that already loops cleanly is unchanged by this) */
    float seam = a->length * 0.25f, back = 0;
    if (seam > 0.25f) seam = 0.25f;
    if (hold == 0 && seam > 0 && t > a->length - seam) { back = (t - (a->length - seam)) / seam; back = back * back * (3 - 2 * back); }
    for (int c = 0; c < a->nch; c++) {
        const CrChannel* ch = &a->ch[c];
        float* v = ch->path == 0 ? out[ch->node].t : ch->path == 1 ? out[ch->node].r : out[ch->node].s;
        cr_sample(ch, t, v);
        if (back > 0) {
            float z[4] = {0, 0, 0, 1}, d = 0, l = 0;
            const int n = ch->path == 1 ? 4 : 3;
            cr_sample(ch, 0, z);
            if (n == 4) for (int k = 0; k < 4; k++) d += v[k] * z[k];
            for (int k = 0; k < n; k++) { v[k] = v[k] * (1 - back) + z[k] * (d < 0 ? -back : back); l += v[k] * v[k]; }
            if (n == 4 && l > 1e-12f) { l = 1.0f / sqrtf(l); for (int k = 0; k < 4; k++) v[k] *= l; }
        }
    }
}

/* the racer's state as a pseudo animation id (1000 + state) with the state's own clock, for the next draw */
static struct { int id, fresh; float time; } g_cr_state[8];
void gx_custom_racer_state_set(unsigned racer, int state_id, uint32_t time_bits) {
    if (racer >= 8) return;
    g_cr_state[racer].id = state_id;
    memcpy(&g_cr_state[racer].time, &time_bits, 4);
    g_cr_state[racer].fresh = 1;
}
/* the base racer's skeleton of this frame (gx_fifo.c GX_XF_CUSTOM_POSE), used by the next draw of that racer */
static struct { unsigned nodes; int fresh; float rel[160][12], ib[160][12]; } g_cr_base[8];
void gx_custom_racer_pose_set(unsigned racer, unsigned nodes, const uint8_t* words) {
    if (racer >= 8 || nodes > 160) return;
    for (unsigned k = 0; k < nodes; k++)
        for (int part = 0; part < 2; part++)
            for (int i = 0; i < 12; i++) {
                const uint8_t* b = words + 4 * (k * 24 + (unsigned)part * 12 + (unsigned)i);
                uint32_t w = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
                memcpy(part ? &g_cr_base[racer].ib[k][i] : &g_cr_base[racer].rel[k][i], &w, 4);
            }
    g_cr_base[racer].nodes = nodes;
    g_cr_base[racer].fresh = 1;
}
/* 3x4 rows a * b */
static void cr_mul34(float* o, const float* a, const float* b) {
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++)
            o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + (c == 3 ? a[r * 4 + 3] : 0);
}
/* The follow pose: each joint's skin matrix (column-major 4x4, model space of base node 0) = the base node's skin matrix
 * (its matrix * its inverse bind) after moving our part so that its joint sits on the base node's joint. Returns 0 when
 * the model has no follow list or no pose came this frame. */
/* --- fingers and mouth of a followed figure ---
 * The base racer has no finger joints: the game shows one of six whole hands (relaxed, flat, open, fist, two fingers,
 * pointing). rr_anim.c tells which; the figure's own fingers bend to the same shape. The mouth opens with the loudness
 * of the racer's voice clip (voice_bank.c). Bind space: Y up, the arms held out, palms down. */
static volatile signed char g_cr_hand[8][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};
void gx_custom_racer_hands(unsigned racer, int left, int right) {
    if (racer < 8) { g_cr_hand[racer][0] = (signed char)left; g_cr_hand[racer][1] = (signed char)right; }
}
static volatile float g_cr_ruffle[8];
void gx_custom_racer_ruffle(unsigned racer, float amount) { if (racer < 8) g_cr_ruffle[racer] = amount; }
static void cr_mul3(float* o, const float* a, const float* b) {
    float t[9];
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) t[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
    memcpy(o, t, sizeof t);
}
static void cr_turned(float* o, const float* s, const float* t) {  /* 3x4 rows s, its turn times the 3x3 t */
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) o[r * 4 + c] = s[r * 4] * t[c] + s[r * 4 + 1] * t[3 + c] + s[r * 4 + 2] * t[6 + c];
        o[r * 4 + 3] = s[r * 4 + 3];
    }
}
static void cr_axis_turn(float* o, const float* axis, float deg) {
    const float l = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    const float x = l > 1e-6f ? axis[0] / l : 0, y = l > 1e-6f ? axis[1] / l : 0, z = l > 1e-6f ? axis[2] / l : 0;
    const float a = l > 1e-6f ? deg * 0.01745329f : 0, c = cosf(a), s = sinf(a), k = 1 - c;
    const float t[9] = {c + x * x * k, x * y * k - z * s, x * z * k + y * s, y * x * k + z * s, c + y * y * k, y * z * k - x * s,
                        z * x * k - y * s, z * y * k + x * s, c + z * z * k};
    memcpy(o, t, sizeof t);
}
static void cr_small_parts(const CrModel* m, unsigned racer, int nj, float (*turn)[9], float (*move)[3]) {
    /* bend of a finger's three joints and how far it closes up to the hand's direction, by shape and finger */
    static const float bend[6][5][4] = {
        {{12, 12, 8, 0.35f}, {18, 22, 14, 0.75f}, {28, 32, 20, 0.80f}, {32, 36, 22, 0.80f}, {34, 38, 24, 0.80f}},  /* relaxed */
        {{8, 6, 4, 0.45f}, {5, 7, 5, 0.85f}, {5, 7, 5, 0.85f}, {6, 8, 5, 0.85f}, {8, 9, 6, 0.85f}},                /* flat */
        {{4, 5, 3, 0.10f}, {6, 8, 5, 0.40f}, {6, 9, 6, 0.40f}, {8, 10, 7, 0.40f}, {10, 12, 8, 0.40f}},             /* open */
        {{30, 35, 30, 0.75f}, {72, 88, 55, 0.90f}, {74, 90, 55, 0.90f}, {76, 90, 55, 0.90f}, {78, 90, 55, 0.90f}}, /* fist */
        {{15, 15, 10, 0.40f}, {4, 5, 3, 0.70f}, {4, 5, 3, 0.70f}, {72, 88, 55, 0.90f}, {74, 88, 55, 0.90f}},       /* two fingers */
        {{18, 18, 12, 0.45f}, {3, 4, 3, 0.80f}, {70, 86, 55, 0.90f}, {74, 88, 55, 0.90f}, {76, 88, 55, 0.90f}}};   /* pointing */
    static float now[8][2][5][4], open[8];
    static uint64_t last[8];
    static const float unit[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (int j = 0; j < nj; j++) { memcpy(turn[j], unit, sizeof unit); move[j][0] = move[j][1] = move[j][2] = 0; }
    if (!m->nfinger && !m->nmouth && !m->nruffle) return;
    const uint64_t t = platform_now_ns();
    float dt = last[racer] ? (float)((double)(t - last[racer]) / 1e9) : 1.0f;
    last[racer] = t;
    if (dt > 1.0f) dt = 1.0f;
    const float ease = 1.0f - expf(-dt * 14.0f);
    if (m->nfinger)
        for (int sd = 0; sd < 2; sd++) {
            const int shape = g_cr_hand[racer][sd] >= 0 && g_cr_hand[racer][sd] < 6 ? g_cr_hand[racer][sd] : 0;
            const int hand = m->hand_joint[sd], mid = m->finger[sd][2][0];
            if (hand >= nj || mid >= nj) continue;
            const float hx = m->bind_pos[mid][0] - m->bind_pos[hand][0], hz = m->bind_pos[mid][2] - m->bind_pos[hand][2];
            for (int f = 0; f < 5; f++) {
                float* w = now[racer][sd][f];
                for (int i = 0; i < 4; i++) w[i] += (bend[shape][f][i] - w[i]) * ease;
                const int* fj = m->finger[sd][f];
                if (fj[0] >= nj || fj[1] >= nj || fj[2] >= nj || !fj[1]) continue;
                const float d[3] = {m->bind_pos[fj[1]][0] - m->bind_pos[fj[0]][0], m->bind_pos[fj[1]][1] - m->bind_pos[fj[0]][1], m->bind_pos[fj[1]][2] - m->bind_pos[fj[0]][2]};
                /* close up: about the palm's normal (Y), towards the direction the hand points */
                float off = (atan2f(d[2], d[0]) - atan2f(hz, hx)) * 57.29578f;
                while (off > 180) off -= 360;
                while (off < -180) off += 360;
                static const float up[3] = {0, 1, 0};
                float close[9], b[9];
                cr_axis_turn(close, up, off * w[3]);   /* about +Y an angle takes Z towards X: this lowers the offset */
                const float ax[3] = {d[2], 0, -d[0]};  /* d x (0,-1,0): bends the tip down, into the palm */
                for (int k = 0; k < 3; k++) {
                    cr_axis_turn(b, ax, w[k]);
                    if (k == 0) cr_mul3(turn[fj[0]], close, b); else memcpy(turn[fj[k]], b, sizeof b);
                }
            }
        }
    static float blown[8];
    blown[racer] += (g_cr_ruffle[racer] - blown[racer]) * (1.0f - expf(-dt * 7.0f));
    if (m->nruffle && blown[racer] > 0.01f) {
        /* the energy rises round the figure: strands lift and whip, each at its own beat */
        const float s = (float)((double)(t % 3600000000000ull) / 1e9), a = blown[racer];
        for (int i = 0; i < m->nruffle; i++) {
            const int j = m->ruffle_joint[i];
            if (j >= nj) continue;
            const float ph = (float)i * 1.9f, d = m->ruffle_deg[i] * a;
            const float gust = ca_noise(s * 5.5f + ph, (float)i * 3.7f, 0.5f) - 0.5f;
            static const float side[3] = {1, 0, 0}, fwd[3] = {0, 0, 1};
            float x[9], z[9];
            const float whip = a > 1.0f ? (a - 1.0f) * 0.45f * sinf(s * 29.0f + ph * 1.4f) : 0.0f;  /* the start charge: faster, wider */
            cr_axis_turn(x, side, d * (0.35f + 0.9f * gust + 0.35f * sinf(s * 17.0f + ph) + whip));   /* + = lifts what hangs behind */
            cr_axis_turn(z, fwd, d * (0.55f * sinf(s * 13.0f + ph * 1.7f) + 0.7f * gust));
            cr_mul3(turn[j], x, z);
        }
    }
    if (m->nmouth) {
        float voice_bank_loudness(int racer);
        const float want = voice_bank_loudness((int)racer);
        open[racer] += (want - open[racer]) * (1.0f - expf(-dt * (want > open[racer] ? 40.0f : 18.0f)));
        for (int i = 0; i < m->nmouth; i++) if (m->mouth_joint[i] < nj) for (int k = 0; k < 3; k++) move[m->mouth_joint[i]][k] = m->mouth_move[i][k] * open[racer];
    }
}
static int cr_follow(CrModel* m, unsigned racer, float (*jm)[16], float* gear16) {
    if (!m->nfollow || racer >= 8 || !g_cr_base[racer].fresh) return 0;
    g_cr_base[racer].fresh = 0;
    const unsigned nb = g_cr_base[racer].nodes;
    static float skin[160][12], bpos[160][3];
    for (unsigned i = 0; i < nb; i++) {
        const float* ib = g_cr_base[racer].ib[i];
        cr_mul34(skin[i], g_cr_base[racer].rel[i], ib);
        /* the node's place in the bind pose: -R^-1 t of its inverse bind matrix */
        const float a[3] = {ib[0], ib[1], ib[2]}, b[3] = {ib[4], ib[5], ib[6]}, c[3] = {ib[8], ib[9], ib[10]};
        const float co[3][3] = {{b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]},
                                {c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0]},
                                {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}};
        const float det = a[0] * co[0][0] + a[1] * co[0][1] + a[2] * co[0][2];
        for (int r = 0; r < 3; r++)
            bpos[i][r] = fabsf(det) > 1e-12f ? -(co[0][r] * ib[3] + co[1][r] * ib[7] + co[2][r] * ib[11]) / det : 0;
    }
    if (m->follow_own) {
        /* A figure with other proportions than the base racer (longer legs, smaller feet): moving each part onto the
         * base joint pulled its skin apart between the joints. Here each joint takes only the turn of its base joint
         * (the base's skin matrix has no scale), and stands where its own parent puts it: the first joint goes where
         * the base joint is, every other one at its own bind offset from its parent, turned as the parent is. */
        /* which joint follows which, and its parent: the model's own, found once (it was searched every frame) */
        static int base_kept[8][1024], parent_kept[8][1024];
        static const void* kept_of[8]; static unsigned kept_nb[8];
        int *base_of = base_kept[racer], *parent_of = parent_kept[racer];
        static float wp[1024][3];
        const int nj = m->njoints < 1024 ? m->njoints : 1024;
        const int known = kept_of[racer] == (const void*)m->joint_node && kept_nb[racer] == nb;
        kept_of[racer] = m->joint_node; kept_nb[racer] = nb;
        for (int j = 0; j < nj && !known; j++) {
            int node = m->joint_node[j], base = -1;
            for (int hop = 0; node >= 0 && hop < 64 && base < 0; hop++) {
                for (int k = 0; k < nj; k++)
                    if (m->joint_node[k] == node && m->follow[k] >= 0) { base = m->follow[k]; break; }
                node = m->parent[node];
            }
            base_of[j] = base >= 0 && (unsigned)base < nb ? base : 0;
            parent_of[j] = -1;
            node = m->parent[m->joint_node[j]];
            for (int hop = 0; node >= 0 && hop < 64 && parent_of[j] < 0; hop++) {
                for (int k = 0; k < nj; k++) if (m->joint_node[k] == node) { parent_of[j] = k; break; }
                node = m->parent[node];
            }
        }
        static unsigned char done[1024];
        memset(done, 0, sizeof done);
        static float own_turn[1024][9], all_turn[1024][9], own_move[1024][3];  /* fingers and mouth, in the figure's bind space */
        cr_small_parts(m, racer, nj, own_turn, own_move);
        for (int pass = 0, left = nj; pass < 64 && left > 0; pass++)
            for (int j = 0; j < nj; j++) {
                if (done[j]) continue;
                const int pj = parent_of[j];
                if (pj >= 0 && !done[pj]) continue;
                /* the base joint's turn, after this joint's own small turn and those of its parents */
                if (pj >= 0) cr_mul3(all_turn[j], all_turn[pj], own_turn[j]); else memcpy(all_turn[j], own_turn[j], sizeof own_turn[j]);
                float St[12], Pt[12];
                cr_turned(St, skin[base_of[j]], all_turn[j]);
                const float* S = St;
                if (pj < 0 || m->pin[j]) {  /* where the base joint is now */
                    const float* b = bpos[base_of[j]]; const float* B0 = skin[base_of[j]];
                    for (int r = 0; r < 3; r++) wp[j][r] = B0[r * 4] * b[0] + B0[r * 4 + 1] * b[1] + B0[r * 4 + 2] * b[2] + B0[r * 4 + 3];
                } else {
                    cr_turned(Pt, skin[base_of[pj]], all_turn[pj]);
                    const float* P = Pt;
                    const float d[3] = {m->bind_pos[j][0] - m->bind_pos[pj][0] + own_move[j][0], m->bind_pos[j][1] - m->bind_pos[pj][1] + own_move[j][1], m->bind_pos[j][2] - m->bind_pos[pj][2] + own_move[j][2]};
                    for (int r = 0; r < 3; r++) wp[j][r] = wp[pj][r] + P[r * 4] * d[0] + P[r * 4 + 1] * d[1] + P[r * 4 + 2] * d[2];
                }
                float* o = jm[j];
                const float* q = m->bind_pos[j];
                for (int r = 0; r < 3; r++) {
                    o[r] = S[r * 4]; o[4 + r] = S[r * 4 + 1]; o[8 + r] = S[r * 4 + 2];
                    o[12 + r] = wp[j][r] - (S[r * 4] * q[0] + S[r * 4 + 1] * q[1] + S[r * 4 + 2] * q[2]);
                }
                o[3] = o[7] = o[11] = 0; o[15] = 1;
                done[j] = 1;
                left--;
            }
    } else
    for (int j = 0; j < m->njoints && j < 1024; j++) {
        int node = m->joint_node[j], base = -1;
        for (int hop = 0; node >= 0 && hop < 64; hop++) {  /* its own entry, else the nearest ancestor's */
            for (int k = 0; k < m->njoints && k < 1024; k++)
                if (m->joint_node[k] == node && m->follow[k] >= 0) { base = m->follow[k]; break; }
            if (base >= 0) break;
            node = m->parent[node];
        }
        if (base < 0 || (unsigned)base >= nb) base = 0;
        const float* S = skin[base];
        /* the part is moved as the first joint listed for this base node is (its joint onto the base joint): further
         * joints on the same node (quills, hair, anything without a counterpart) stay where they are on that part */
        int anchor = j;
        for (int k = 0; k < m->njoints && k < 1024; k++)
            if (m->follow[k] == base) { anchor = k; break; }
        const float d[3] = {bpos[base][0] - m->bind_pos[anchor][0], bpos[base][1] - m->bind_pos[anchor][1],
                            bpos[base][2] - m->bind_pos[anchor][2]};
        float* o = jm[j];
        for (int r = 0; r < 3; r++) {
            o[r] = S[r * 4]; o[4 + r] = S[r * 4 + 1]; o[8 + r] = S[r * 4 + 2];
            o[12 + r] = S[r * 4] * d[0] + S[r * 4 + 1] * d[1] + S[r * 4 + 2] * d[2] + S[r * 4 + 3];
        }
        o[3] = o[7] = o[11] = 0; o[15] = 1;
    }
    if (gear16) {
        const unsigned g = (unsigned)m->follow_gear < nb ? (unsigned)m->follow_gear : 0;
        const float* W = g_cr_base[racer].rel[g];
        for (int r = 0; r < 3; r++) { gear16[r] = W[r * 4]; gear16[4 + r] = W[r * 4 + 1]; gear16[8 + r] = W[r * 4 + 2]; gear16[12 + r] = W[r * 4 + 3]; }
        gear16[3] = gear16[7] = gear16[11] = 0; gear16[15] = 1;
    }
    return 1;
}

/* --- a figure on fire ---
 * Thin layers of its own surface, each a little further out along the normals and blown back, carry a flame pattern that
 * streams towards the tail; the pattern is cut harder the further out a layer is, so tongues stand off the feathers.
 * Added light, colours from yellow at the surface to deep red at the tips. */
enum { BURN_LAYERS = 6, BURN_TEX = 128 };
static int cr_burn_texture(int layer) {
    static int id[BURN_LAYERS], made;
    if (!made) {
        made = 1;
        for (int l = 0; l < BURN_LAYERS; l++) {
            id[l] = -1;
            uint8_t* px = malloc(BURN_TEX * BURN_TEX * 4);
            if (!px) continue;
            const float cut = 0.34f + 0.30f * (float)l / (BURN_LAYERS - 1);
            for (int y = 0; y < BURN_TEX; y++)
                for (int x = 0; x < BURN_TEX; x++) {
                    float v = 0, w = 0.5f;
                    for (int o = 0, per = 5; o < 4; o++, per *= 2, w *= 0.5f) {  /* tiling value noise */
                        const float fx = (float)x * (float)per / BURN_TEX, fy = (float)y * (float)per / BURN_TEX;
                        const int ix = (int)fx, iy = (int)fy;
                        float tx = fx - (float)ix, ty = fy - (float)iy;
                        tx = tx * tx * (3 - 2 * tx); ty = ty * ty * (3 - 2 * ty);
                        const float a = ca_hash(ix % per, iy % per, 90 + o), b = ca_hash((ix + 1) % per, iy % per, 90 + o);
                        const float c = ca_hash(ix % per, (iy + 1) % per, 90 + o), d = ca_hash((ix + 1) % per, (iy + 1) % per, 90 + o);
                        v += w * ((a + (b - a) * tx) * (1 - ty) + (c + (d - c) * tx) * ty);
                    }
                    uint8_t* p = px + (size_t)(y * BURN_TEX + x) * 4;
                    p[0] = p[1] = p[2] = 255;
                    p[3] = (uint8_t)(255.0f * ca_smooth(cut, cut + 0.17f, v / 0.9375f));
                }
            id[l] = gx_texture_from_rgba(BURN_TEX, BURN_TEX, px);
        }
    }
    return id[layer];
}
/* A thin rim of fire that follows the burning figure's outline: its own shape a little larger, set behind it (away from
 * the eye), so only what stands out past the body shows. */
static void cr_contour(const CrModel* m, const float (*pos)[3], const float (*nrm)[3], const uint32_t* transform) {
    float M[12], c[3] = {0}, eye[3];
    memcpy(M, transform, sizeof M);
    if (m->nverts <= 0) return;
    for (int v = 0; v < m->nverts; v++) for (int a = 0; a < 3; a++) c[a] += pos[v][a];
    for (int a = 0; a < 3; a++) c[a] /= (float)m->nverts;
    const float s2 = M[0] * M[0] + M[4] * M[4] + M[8] * M[8];
    if (!(s2 > 0)) return;
    for (int a = 0; a < 3; a++) eye[a] = -(M[a] * M[3] + M[4 + a] * M[7] + M[8 + a] * M[11]) / s2;
    const float t = (float)((double)(race_clock_ns() % 3600000000000ull) / 1e9);
    for (int l = 0; l < 3; l++) {
        const float reach = m->burn * (0.75f + 0.55f * (float)l);
        const int tex = l ? cr_burn_texture(2 * l - 1) : -1;   /* the innermost is whole, the outer two flicker */
        for (int p = 0; p < m->nprim; p++) {
            const CrPrim* cp = &m->prim[p];
            if (cp->hidden) continue;
            GxFrame* f = frame();
            if (f->nverts + cp->count > f->cap_verts) gx_decode_sync();
            f->verts = grow(f->verts, &f->cap_verts, f->nverts + cp->count, sizeof *f->verts);
            f->idx = grow(f->idx, &f->cap_idx, f->nidx + cp->count, sizeof *f->idx);
            const uint32_t first = f->nidx;
            cr_share_begin();
            for (uint32_t i = 0; i < cp->count; i++) {
                const uint32_t v = m->idx[cp->first + i];
                if (cr_shared(f, v)) continue;
                const float *q = pos[v], *n = nrm[v];
                float d[3] = {q[0] - c[0], q[1] - c[1], q[2] - c[2]}, e[3];
                const float ld = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), ln = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                GxVertex* o = &f->verts[f->nverts++];
                memset(o, 0, sizeof *o);
                for (int a = 0; a < 3; a++) o->pos[a] = q[a] + (ld > 0 ? d[a] / ld * reach * fminf(1.0f, ld * 2.0f) : 0) + (ln > 0 ? n[a] / ln * reach * 0.6f : 0);
                float le = 0;
                for (int a = 0; a < 3; a++) { e[a] = o->pos[a] - eye[a]; le += e[a] * e[a]; }
                le = sqrtf(le);
                if (le > 0) for (int a = 0; a < 3; a++) o->pos[a] += e[a] / le * 0.45f;
                o->nrm[1] = 1.0f;
                o->col[0][0] = 1.0f; o->col[0][1] = 0.50f - 0.14f * (float)l; o->col[0][2] = 0.06f; o->col[0][3] = l ? 0.42f : 0.20f;
                o->tex[0][0] = q[0] * 1.4f + q[1] * 0.9f + 0.31f * (float)l;
                o->tex[0][1] = q[2] * 0.7f + t * 1.7f;
            }
            aura_submit(f, transform, first, tex, 0);
        }
    }
}
static void cr_burn(const CrModel* m, const float (*pos)[3], const float (*nrm)[3], const uint32_t* transform) {
    const float t = (float)((double)(race_clock_ns() % 3600000000000ull) / 1e9);
    for (int l = 0; l < BURN_LAYERS; l++) {
        const int tex = cr_burn_texture(l);
        const float k = (float)l / (BURN_LAYERS - 1);
        const float out = m->burn * (0.03f + 0.97f * k), back = m->burn * 1.5f * k * k, flow = t * (1.5f + 0.5f * k);
        const float light = 0.34f + 0.30f * k;  /* faint on the feathers, so the bird is still seen; the tongues carry the fire */
        const float red = 1.0f, green = 0.46f - 0.26f * k, blue = 0.06f * (1.0f - k);
        for (int p = 0; p < m->nprim; p++) {
            const CrPrim* cp = &m->prim[p];
            if (cp->hidden || tex < 0 || (m->burn_some && !cp->burns)) continue;
            GxFrame* f = frame();
            if (f->nverts + cp->count > f->cap_verts) gx_decode_sync();
            f->verts = grow(f->verts, &f->cap_verts, f->nverts + cp->count, sizeof *f->verts);
            f->idx = grow(f->idx, &f->cap_idx, f->nidx + cp->count, sizeof *f->idx);
            const uint32_t first = f->nidx;
            cr_share_begin();
            for (uint32_t i = 0; i < cp->count; i++) {
                const uint32_t v = m->idx[cp->first + i];
                if (cr_shared(f, v)) continue;
                const float* q = pos[v];
                const float* n = nrm[v];
                const float ln = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), s = ln > 0 ? out / ln : 0;
                const float sway = sinf(t * 9.0f + q[0] * 5.0f + q[2] * 7.0f) * m->burn * 0.22f * k;
                GxVertex* o = &f->verts[f->nverts++];
                memset(o, 0, sizeof *o);
                o->pos[0] = q[0] + n[0] * s + sway;
                o->pos[1] = q[1] + n[1] * s + back * 0.45f;
                o->pos[2] = q[2] + n[2] * s - back;
                o->nrm[1] = 1.0f;
                o->col[0][0] = red; o->col[0][1] = green; o->col[0][2] = blue; o->col[0][3] = light;
                o->tex[0][0] = q[0] * 1.15f + q[1] * 0.80f + 0.13f * (float)l;
                o->tex[0][1] = q[2] * 0.55f + flow;
            }
            aura_submit(f, transform, first, tex, 0);
        }
    }
}

void gx_draw_custom_racer(const uint32_t* board, const uint32_t* ground_mtx, unsigned racer, int anim_id, float time,
                          int anim_from, float phase_from, float phase, float weight) {
    if (g_drop || racer >= 8) return;
    if (anim_id == -2 || anim_id == -3) { cr_draw_gear_only(board, racer, anim_id == -3 ? ground_mtx : NULL); return; }
    if (!g_cr_name[racer][0]) return;
    g_cr_light_of = racer;
    CrModel* m = &g_cr[racer];
    if (g_cr_dirty[racer]) {
        /* another character or gear. The one before is kept aside: a racer that changes to and fro in a race (its
         * flight figure) loads each model once */
        static CrModel aside[8];
        static char aside_key[8][128], now_key[8][128];
        char key[128];
        g_cr_dirty[racer] = 0;
        snprintf(key, sizeof key, "%s|%s", g_cr_name[racer], g_cr_gear[racer]);
        if (strcmp(key, now_key[racer])) {
            if (!strcmp(key, aside_key[racer])) {
                static CrModel t;
                t = *m; *m = aside[racer]; aside[racer] = t;
                snprintf(aside_key[racer], sizeof aside_key[racer], "%s", now_key[racer]);
            } else {
                if (m->loaded > 0) { aside[racer] = *m; snprintf(aside_key[racer], sizeof aside_key[racer], "%s", now_key[racer]); }
                memset(m, 0, sizeof *m);
            }
            snprintf(now_key[racer], sizeof now_key[racer], "%s", key);
        }
    }
    if (!m->loaded) m->loaded = cr_load(m, racer) ? 1 : -1;
    if (m->loaded < 0) return;
    int clip = m->default_clip, on_ground = 0;
    float hold = 0;
    int gesture = 0;
    float gesture_time = 0;
    if (racer < 8 && g_cr_state[racer].fresh) {  /* a clip named for the racer's state: it plays alone, on the state's clock */
        g_cr_state[racer].fresh = 0;
        if (anim_id >= 0 && m->gesture_state && (g_cr_state[racer].id == 1000 + m->gesture_state || (m->gesture_state_b && g_cr_state[racer].id == 1000 + m->gesture_state_b))) { gesture = 1; gesture_time = g_cr_state[racer].time; }
        if (anim_id >= 0)
            for (int i = 0; i < m->nmap; i++)
                if (m->map_id[i] == g_cr_state[racer].id) { anim_id = anim_from = g_cr_state[racer].id; phase = phase_from = g_cr_state[racer].time; weight = 1.0f; break; }
    }
    int mapped = 0;
    for (int i = 0; i < m->nmap; i++) if (m->map_id[i] == anim_id) { clip = m->map_clip[i]; on_ground = m->map_ground[i]; hold = m->map_end[i]; mapped = 1; }
    /* the clip the game is leaving (its "current" one), while it blends to anim_id: vanilla racers show both */
    int clip_from = m->default_clip, ground_from = 0, blend = anim_id >= 0 && anim_from >= 0 && weight < 0.999f;
    float hold_from = 0;
    if (!isfinite(weight) || weight < 0) weight = 0;
    int mapped_from = 0;
    if (blend) for (int i = 0; i < m->nmap; i++) if (m->map_id[i] == anim_from) { clip_from = m->map_clip[i]; ground_from = m->map_ground[i]; hold_from = m->map_end[i]; mapped_from = 1; }
    /* one side is a clip of its own, the other follows the base racer: the clip is posed alone and the two figures
     * are mixed by the game's blend weight further down (the base's skeleton is already the game's own blend) */
    const int cross = blend && m->nfollow && mapped != mapped_from;
    if (blend && !m->nfollow && !mapped && !mapped_from) blend = 0;  /* its one clip for everything: nothing to mix, it starts anew */
    if (cross) {
        blend = 0;
        if (!mapped) { clip = clip_from; hold = hold_from; phase = phase_from; on_ground = ground_from; }
    }
    const uint32_t* transform = on_ground ? ground_mtx : board;
    uint32_t mixed_mtx[12];
    if (blend && ground_from != on_ground) {  /* one stands on the ground, the other on the board: the place blends too */
        float a[12], b[12];
        memcpy(a, ground_from ? ground_mtx : board, sizeof a);
        memcpy(b, transform, sizeof b);
        for (int i = 0; i < 12; i++) a[i] += (b[i] - a[i]) * weight;
        memcpy(mixed_mtx, a, sizeof mixed_mtx);
        transform = mixed_mtx;
    }
    uint32_t card_mtx[12];
    if (anim_id == -1) {  /* the card figure: view * T(card_offset) * RotY(card_yaw) * S(card_scale) */
        float tm[12], o[12];
        const float yaw = m->card_yaw * 3.14159265f / 180.0f, cs = cosf(yaw) * m->card_scale, sn = sinf(yaw) * m->card_scale;
        const float L[12] = {cs, 0, sn, m->card_offset[0], 0, m->card_scale, 0, m->card_offset[1], -sn, 0, cs, m->card_offset[2]};
        memcpy(tm, transform, sizeof tm);
        for (int rr = 0; rr < 3; rr++)
            for (int cc = 0; cc < 4; cc++)
                o[rr * 4 + cc] = tm[rr * 4] * L[cc] + tm[rr * 4 + 1] * L[4 + cc] + tm[rr * 4 + 2] * L[8 + cc] + (cc == 3 ? tm[rr * 4 + 3] : 0);
        memcpy(card_mtx, o, sizeof card_mtx);
        transform = card_mtx;
    }
    /* pose: rest, then the clip's channels (looping), then world matrices down the hierarchy */
    static CrTrs local[1024];
    static float world[1024][16];
    if (m->nnodes > 1024) return;
    cr_pose(m, clip, time, phase, hold, local);
    if (blend) {
        static CrTrs from[1024];
        cr_pose(m, clip_from, time, phase_from, hold_from, from);
        const float w = weight, u = 1 - weight;
        for (int i = 0; i < m->nnodes; i++) {
            float d = 0, q[4], l = 0;
            for (int k = 0; k < 3; k++) {
                local[i].t[k] = from[i].t[k] * u + local[i].t[k] * w;
                local[i].s[k] = from[i].s[k] * u + local[i].s[k] * w;
            }
            for (int k = 0; k < 4; k++) d += from[i].r[k] * local[i].r[k];
            for (int k = 0; k < 4; k++) { q[k] = from[i].r[k] * u + local[i].r[k] * (d < 0 ? -w : w); l += q[k] * q[k]; }
            l = l > 1e-12f ? 1.0f / sqrtf(l) : 1;
            for (int k = 0; k < 4; k++) local[i].r[k] = q[k] * l;
        }
    }
    /* a parent before its children, whatever order the file lists them in: Blender's exports do not keep it, and a
     * child then took its parent's place from the frame before (at a change of figure: from the other figure, so the
     * phoenix took off stretched over the screen; user, 2026-12-24) */
    static unsigned char placed[1024];
    memset(placed, 0, sizeof placed);
    for (int i = 0; i < m->nnodes; i++) {
        int chain[64], n = 0;
        for (int k = i; k >= 0 && k < 1024 && !placed[k] && n < 64; k = m->parent[k]) chain[n++] = k;
        while (n > 0) {
            const int k = chain[--n];
            float lm[16];
            cr_mat_trs(lm, &local[k]);
            if (m->parent[k] >= 0) cr_mul(world[k], world[m->parent[k]], lm);
            else memcpy(world[k], lm, sizeof lm);
            placed[k] = 1;
        }
    }
    static float jm[1024][16];
    for (int j = 0; j < m->njoints && j < 1024; j++) cr_mul(jm[j], world[m->joint_node[j]], m->inv_bind[j]);
    /* no clip of its own for this animation: the figure follows the base racer's skeleton as the game poses it */
    static float follow_gear[16];
    int following = 0;
    if (cross && ground_mtx) {
        static float jf[1024][16];
        if (cr_follow(m, racer, jf, follow_gear)) {
            const float share = mapped ? 1.0f - weight : weight;  /* the following figure's part */
            float tg[12], tc[12], gi[12], c2g[12];
            memcpy(tg, ground_mtx, sizeof tg);
            memcpy(tc, transform, sizeof tc);
            int same = !memcmp(tg, tc, sizeof tg);
            if (!same) {  /* the clip's figure into the ground's space: ground^-1 * its own place */
                const float a[3] = {tg[0], tg[1], tg[2]}, b[3] = {tg[4], tg[5], tg[6]}, c[3] = {tg[8], tg[9], tg[10]};
                const float co[3][3] = {{b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]},
                                        {c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0]},
                                        {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}};
                const float det = a[0] * co[0][0] + a[1] * co[0][1] + a[2] * co[0][2];
                if (fabsf(det) < 1e-12f) same = 1;
                else {
                    for (int r = 0; r < 3; r++) {
                        for (int k = 0; k < 3; k++) gi[r * 4 + k] = co[k][r] / det;
                        gi[r * 4 + 3] = -(gi[r * 4] * tg[3] + gi[r * 4 + 1] * tg[7] + gi[r * 4 + 2] * tg[11]);
                    }
                    cr_mul34(c2g, gi, tc);
                }
            }
            for (int j = 0; j < m->njoints && j < 1024; j++) {
                float cj[16];
                memcpy(cj, jm[j], sizeof cj);
                if (!same)
                    for (int col = 0; col < 4; col++)
                        for (int r = 0; r < 3; r++)
                            cj[col * 4 + r] = c2g[r * 4] * jm[j][col * 4] + c2g[r * 4 + 1] * jm[j][col * 4 + 1] + c2g[r * 4 + 2] * jm[j][col * 4 + 2] + (col == 3 ? c2g[r * 4 + 3] : 0);
                for (int k = 0; k < 16; k++) jm[j][k] = cj[k] + (jf[j][k] - cj[k]) * share;
            }
            following = 1;
        }
    } else if (gesture && m->held_ok && ground_mtx) {
        /* the push: the pose held from before the state, both arms swung to point ahead (model space: y up, +z front) */
        float k = gesture_time / 0.15f;
        k = k < 0 ? 0 : k > 1 ? 1 : k;
        k = k * k * (3 - 2 * k);
        memcpy(jm, m->held, sizeof(float) * 16 * (size_t)(m->njoints < 1024 ? m->njoints : 1024));
        memcpy(follow_gear, m->held_gear, sizeof follow_gear);
        for (int arm = 0; arm < 2; arm++) {
            const int sh = m->gesture_joint[arm * 2], hd = m->gesture_joint[arm * 2 + 1];
            if (sh < 0 || hd < 0 || sh >= m->njoints || hd >= m->njoints || sh >= 1024 || hd >= 1024) continue;
            float P[3], H[3], d[3], t[3] = {arm ? -0.32f : 0.32f, 0.12f, 1.0f}, ax[3];
            for (int r = 0; r < 3; r++) {
                P[r] = jm[sh][r] * m->bind_pos[sh][0] + jm[sh][4 + r] * m->bind_pos[sh][1] + jm[sh][8 + r] * m->bind_pos[sh][2] + jm[sh][12 + r];
                H[r] = jm[hd][r] * m->bind_pos[hd][0] + jm[hd][4 + r] * m->bind_pos[hd][1] + jm[hd][8 + r] * m->bind_pos[hd][2] + jm[hd][12 + r];
                d[r] = H[r] - P[r];
            }
            float dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), tl = sqrtf(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
            if (dl < 1e-5f) continue;
            for (int r = 0; r < 3; r++) { d[r] /= dl; t[r] /= tl; }
            ax[0] = d[1] * t[2] - d[2] * t[1]; ax[1] = d[2] * t[0] - d[0] * t[2]; ax[2] = d[0] * t[1] - d[1] * t[0];
            float al = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]), dot = d[0] * t[0] + d[1] * t[1] + d[2] * t[2];
            if (al < 1e-5f) continue;
            for (int r = 0; r < 3; r++) ax[r] /= al;
            const float ang = atan2f(al, dot) * k, cs = cosf(ang), sn = sinf(ang), ic = 1 - cs;
            const float R[3][3] = {{cs + ax[0] * ax[0] * ic, ax[0] * ax[1] * ic - ax[2] * sn, ax[0] * ax[2] * ic + ax[1] * sn},
                                   {ax[1] * ax[0] * ic + ax[2] * sn, cs + ax[1] * ax[1] * ic, ax[1] * ax[2] * ic - ax[0] * sn},
                                   {ax[2] * ax[0] * ic - ax[1] * sn, ax[2] * ax[1] * ic + ax[0] * sn, cs + ax[2] * ax[2] * ic}};
            for (int j = 0; j < m->njoints && j < 1024; j++) {  /* the shoulder and everything that hangs from it */
                int node = m->joint_node[j], in = 0;
                for (int hop = 0; node >= 0 && hop < 64; hop++) { if (node == m->joint_node[sh]) { in = 1; break; } node = m->parent[node]; }
                if (!in) continue;
                float o[16];
                memcpy(o, jm[j], sizeof o);
                for (int c = 0; c < 4; c++) {
                    const float v[3] = {o[c * 4] - (c == 3 ? P[0] : 0), o[c * 4 + 1] - (c == 3 ? P[1] : 0), o[c * 4 + 2] - (c == 3 ? P[2] : 0)};
                    for (int r = 0; r < 3; r++) jm[j][c * 4 + r] = R[r][0] * v[0] + R[r][1] * v[1] + R[r][2] * v[2] + (c == 3 ? P[r] : 0);
                }
            }
        }
        following = 1;
    } else if (!mapped && anim_id >= 0 && ground_mtx) {
        following = cr_follow(m, racer, jm, follow_gear);
        if (following && !gesture) {  /* remembered for a gesture that may start next */
            memcpy(m->held, jm, sizeof(float) * 16 * (size_t)(m->njoints < 1024 ? m->njoints : 1024));
            memcpy(m->held_gear, follow_gear, sizeof m->held_gear);
            m->held_ok = 1;
        }
    }
    if (following) transform = ground_mtx;
    if (racer < 8) g_cr_base[racer].fresh = 0;
    const float* gear_world = following ? follow_gear : m->gear_joint >= 0 && m->gear_joint < m->njoints ? world[m->joint_node[m->gear_joint]] : NULL;
    /* A change of clip, or between a clip and following the base racer, is eased over a few frames from the pose last
     * drawn (user, 2026-12-22: on-foot moves snapped from one to the next). Poses are kept in the ground's space, so
     * the camera and the racer's own travel do not enter. Not on the card. */
    static uint32_t ease_mtx[12];
    static float ease_gear[16];
    if (anim_id >= 0 && ground_mtx && racer < 8) {
        enum { EASE_FRAMES = 9 };
        static float (*prev)[1025][16], (*from)[1025][16];
        static float cur[1025][16];
        static int key[8], have[8];
        static unsigned long long at[8], seen[8];
        if (!prev) { prev = calloc(8, sizeof *prev); from = calloc(8, sizeof *from); }
        const int nj = m->njoints < 1024 ? m->njoints : 1024;
        const int now_key = gesture ? -3 : following ? -2 : clip;
        float tg[12], tc[12], gi[12], c2g[12];
        memcpy(tg, ground_mtx, sizeof tg);
        memcpy(tc, transform, sizeof tc);
        int same = !memcmp(tg, tc, sizeof tg), ok = prev && from;
        static const CrPrim* figure[8];  /* another figure's joints are no pose to ease from: it came out stretched over the
                                          * screen for its first frames (the phoenix taking off, 2026-12-24) */
        if (figure[racer] != m->prim) { figure[racer] = m->prim; have[racer] = 0; }
        if (!same) {
            const float a[3] = {tg[0], tg[1], tg[2]}, b[3] = {tg[4], tg[5], tg[6]}, c[3] = {tg[8], tg[9], tg[10]};
            const float co[3][3] = {{b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]},
                                    {c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0]},
                                    {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}};
            const float det = a[0] * co[0][0] + a[1] * co[0][1] + a[2] * co[0][2];
            if (fabsf(det) < 1e-12f) ok = 0;
            else {
                for (int r = 0; r < 3; r++) {
                    for (int k = 0; k < 3; k++) gi[r * 4 + k] = co[k][r] / det;
                    gi[r * 4 + 3] = -(gi[r * 4] * tg[3] + gi[r * 4 + 1] * tg[7] + gi[r * 4 + 2] * tg[11]);
                }
                cr_mul34(c2g, gi, tc);
            }
        }
        if (ok) {
            for (int j = 0; j <= nj; j++) {
                const float* src = j < nj ? jm[j] : gear_world;
                if (!src) { memset(cur[j], 0, sizeof cur[j]); cur[j][0] = cur[j][5] = cur[j][10] = cur[j][15] = 1; continue; }
                memcpy(cur[j], src, sizeof cur[j]);
                if (!same)
                    for (int col = 0; col < 4; col++)
                        for (int r = 0; r < 3; r++)
                            cur[j][col * 4 + r] = c2g[r * 4] * src[col * 4] + c2g[r * 4 + 1] * src[col * 4 + 1] + c2g[r * 4 + 2] * src[col * 4 + 2] + (col == 3 ? c2g[r * 4 + 3] : 0);
            }
            if (have[racer] && g_frames - seen[racer] <= 2) {
                if (now_key != key[racer]) { memcpy(from[racer], prev[racer], sizeof *from); at[racer] = g_frames; }
            } else at[racer] = 0;  /* first seen, or back after a pause: no ease */
            key[racer] = now_key;
            if (at[racer] && g_frames - at[racer] < EASE_FRAMES) {
                float k = (float)(g_frames - at[racer] + 1) / (float)EASE_FRAMES;
                k = k * k * (3 - 2 * k);
                for (int j = 0; j <= nj; j++)
                    for (int e = 0; e < 16; e++) cur[j][e] = from[racer][j][e] + (cur[j][e] - from[racer][j][e]) * k;
            }
            memcpy(prev[racer], cur, sizeof *prev);
            seen[racer] = g_frames;
            have[racer] = 1;
            memcpy(jm, cur, sizeof(float) * 16 * (size_t)nj);
            if (gear_world) { memcpy(ease_gear, cur[nj], sizeof ease_gear); gear_world = ease_gear; }
            memcpy(ease_mtx, ground_mtx, sizeof ease_mtx);
            transform = ease_mtx;
        }
    }
    static float (*sp)[3], (*sn)[3];
    static int cap;
    if (cap < m->nverts) { cap = m->nverts; sp = realloc(sp, sizeof *sp * (size_t)cap); sn = realloc(sn, sizeof *sn * (size_t)cap); }
    for (int v = 0; v < m->nverts; v++) {
        float p[3] = {0, 0, 0}, n[3] = {0, 0, 0};
        for (int k = 0; k < 4; k++) {
            float wt = m->w[v][k];
            if (wt <= 0) continue;
            const float* M = jm[m->j[v][k] < m->njoints ? m->j[v][k] : 0];
            for (int r = 0; r < 3; r++) {
                p[r] += wt * (M[r] * m->pos[v][0] + M[4 + r] * m->pos[v][1] + M[8 + r] * m->pos[v][2] + M[12 + r]);
                n[r] += wt * (M[r] * m->nrm[v][0] + M[4 + r] * m->nrm[v][1] + M[8 + r] * m->nrm[v][2]);
            }
        }
        memcpy(sp[v], p, sizeof p);
        memcpy(sn[v], n, sizeof n);
    }
    /* The gear never sinks into the track (user, 2026-12-22: "clipping the ground ... entirely invisible"): the game
     * holds its own thin boards about 0.33 above the racer's base and lower in some animations, and a clip marked
     * "ground" puts the figure on the base itself. When the underside of our gear would be below the base's plane,
     * figure and gear are lifted together along the base's up axis by the missing height. Not on the card. */
    uint32_t lifted[12];
    if (m->gnprim && anim_id >= 0 && ground_mtx && !following) {
        if (!m->gear_low_set) {
            m->gear_low_set = 1;
            m->gear_low = 0;
            for (int v = 0; v < m->gnverts; v++) if (m->gpos[v][1] < m->gear_low) m->gear_low = m->gpos[v][1];
        }
        float tm[12], gm[12], g[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        memcpy(tm, transform, sizeof tm);
        memcpy(gm, ground_mtx, sizeof gm);
        if (gear_world) memcpy(g, gear_world, sizeof g);
        const float ly = m->gear_offset[1] + m->gear_low;  /* the underside, in the gear joint's space */
        const float px = g[12] + g[0] * m->gear_offset[0] + g[4] * ly + g[8] * m->gear_offset[2];
        const float py = g[13] + g[1] * m->gear_offset[0] + g[5] * ly + g[9] * m->gear_offset[2];
        const float pz = g[14] + g[2] * m->gear_offset[0] + g[6] * ly + g[10] * m->gear_offset[2];
        float up[3] = {gm[1], gm[5], gm[9]}, ul = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]), h = 0;
        if (ul > 1e-6f) {
            for (int r = 0; r < 3; r++) {
                up[r] /= ul;
                h += (tm[r * 4] * px + tm[r * 4 + 1] * py + tm[r * 4 + 2] * pz + tm[r * 4 + 3] - gm[r * 4 + 3]) * up[r];
            }
            if (h < 0 && h > -1.0f) {
                for (int r = 0; r < 3; r++) tm[r * 4 + 3] -= h * up[r];
                memcpy(lifted, tm, sizeof lifted);
                transform = lifted;
            }
        }
    }
    uint32_t sized[12];
    if (m->size > 0.05f && m->size != 1.0f && anim_id >= 0) {
        float tm[12];
        memcpy(tm, transform, sizeof tm);
        for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) tm[r * 4 + k] *= m->size;
        memcpy(sized, tm, sizeof sized);
        transform = sized;
    }
    GxFrame* f = frame();
    const uint32_t tag = g_gx.xf_reg[GX_XR_RACER];
    g_gx.xf_reg[GX_XR_RACER] = 0;  /* our own draws: no racer colour adjustment */
    if (m->burn > 0 && !m->burn_some) {  /* its own colours show through as embers */
        static const float ember[3] = {0.95f, 0.50f, 0.30f};
        for (int p = 0; p < m->nprim; p++) for (int k = 0; k < 3; k++) if (!m->embers) m->prim[p].color[k] *= ember[k];
        m->embers = 1;
    }
    cr_emit(f, (const float (*)[3])sp, (const float (*)[3])sn, (const float (*)[2])m->uv, m->idx, m->prim, m->nprim, transform);
    if (m->burn > 0) {
        cr_burn(m, (const float (*)[3])sp, (const float (*)[3])sn, transform);
        if (!m->burn_some) cr_contour(m, (const float (*)[3])sp, (const float (*)[3])sn, transform);
    }
    if (m->gnprim) {
        /* the gear rides the joint the clips move it with (gear_joint), then the authored offset */
        uint32_t gt[12];
        float tm[12], g[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, o[12];
        memcpy(tm, transform, sizeof tm);
        if (gear_world) memcpy(g, gear_world, sizeof g);
        g[12] += g[0] * m->gear_offset[0] + g[4] * m->gear_offset[1] + g[8] * m->gear_offset[2];
        g[13] += g[1] * m->gear_offset[0] + g[5] * m->gear_offset[1] + g[9] * m->gear_offset[2];
        g[14] += g[2] * m->gear_offset[0] + g[6] * m->gear_offset[1] + g[10] * m->gear_offset[2];
        for (int r = 0; r < 3; r++)  /* rows of the transform times the column-major joint matrix */
            for (int c = 0; c < 4; c++)
                o[r * 4 + c] = tm[r * 4] * g[c * 4] + tm[r * 4 + 1] * g[c * 4 + 1] + tm[r * 4 + 2] * g[c * 4 + 2] + (c == 3 ? tm[r * 4 + 3] : 0);
        memcpy(gt, o, sizeof gt);
        cr_emit(f, (const float (*)[3])m->gpos, (const float (*)[3])m->gnrm, (const float (*)[2])m->guv, m->gidx, m->gprim, m->gnprim, gt);
    }
    if (m->inprim && anim_id >= 0 && racer < 8 && g_cr_state[racer].id == 1000 + m->item_state && m->item_joint >= 0 &&
        m->item_joint < m->njoints && m->item_joint < 1024) {
        /* joint skin matrix * T(joint's bind place + offset) * Rz Ry Rx * S, then the figure's own transform */
        const float* J = jm[m->item_joint];
        const float* bp = m->bind_pos[m->item_joint];
        const float d2r = 3.14159265f / 180.0f, sc = m->item_scale;
        const float cx = cosf(m->item_rot[0] * d2r), sx = sinf(m->item_rot[0] * d2r), cy = cosf(m->item_rot[1] * d2r),
                    sy = sinf(m->item_rot[1] * d2r), cz = cosf(m->item_rot[2] * d2r), sz = sinf(m->item_rot[2] * d2r);
        const float R[3][3] = {{cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx},
                               {sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx},
                               {-sy, cy * sx, cy * cx}};
        const float t[3] = {bp[0] + m->item_off[0], bp[1] + m->item_off[1], bp[2] + m->item_off[2]};
        float L[12], W[12], tm[12], o[12];
        for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) L[r * 4 + c] = R[r][c] * sc; L[r * 4 + 3] = t[r]; }
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++)
                W[r * 4 + c] = J[r] * L[c] + J[4 + r] * L[4 + c] + J[8 + r] * L[8 + c] + (c == 3 ? J[12 + r] : 0);
        memcpy(tm, transform, sizeof tm);
        cr_mul34(o, tm, W);
        uint32_t it[12];
        memcpy(it, o, sizeof it);
        cr_unlit = 1;
        cr_emit(f, (const float (*)[3])m->ipos, (const float (*)[3])m->inrm, (const float (*)[2])m->iuv, m->iidx, m->iprim, m->inprim, it);
        cr_unlit = 0;
    }
    g_gx.xf_reg[GX_XR_RACER] = tag;
}

void gx_custom_racer_set(unsigned racer, const char* character, const char* gear) {
    if (racer >= 8) return;
    snprintf(g_cr_name[racer], sizeof g_cr_name[racer], "%s", character ? character : "");
    snprintf(g_cr_gear[racer], sizeof g_cr_gear[racer], "%s", gear ? gear : "");
    g_cr_dirty[racer] = 1;
}
