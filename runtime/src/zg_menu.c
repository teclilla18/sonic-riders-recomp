/* Zero Gravity's own Course Select, one to one, behind R in Track Select (user, 2026-12-27).
 *
 * `Zero Gravity Menu/menu.zgm` in the mods folder (tools/zg_build_menu.py, from the player's own disc) holds the screen as Zero
 * Gravity has it: pictures, shapes cut into triangles, and clips with their timelines. This file plays the two clips of the
 * screen, `_Trackselect` (the map with its eight places) and `_Trackselect_free` (the two courses of a place), does what their
 * scripts asked Zero Gravity's program to do, and hands the triangles to gx_zg_menu.h, which draws them with the game's own
 * pictures. Buttons are the GameCube's.
 *
 * R in Track Select (Free Race, offline) opens it with a sweep across the screen and its own song; R again, or B on the map, goes back.
 * A course is raced in Metal City's place: mods_course_use() lays the converted course (mod.ini `zg_course = <1-16>`, enabled or
 * not) over that track's files, and this file then presses the buttons that choose Metal City underneath. Whoever picks a track in
 * Riders' own menu gets the disc's (or his enabled mod's) files again.
 *
 * Threads: the controllers are read on the game thread, the picture is made on the drawing one. They share the few volatile words
 * below: buttons go one way, `g_cover` (what the game may hear) and the presses for it the other.
 *
 * SR_ZGMENU=<n>,<n>... (tests): at these steps of Track Select's own clock a button: R, A, B, <, >, for example "R60,>150,A230". */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "game_addrs.h"
#include "runtime.h"
int gx_texture_from_rgba(uint32_t w, uint32_t h, uint8_t* px);     /* gx_texture.c; keeps px */
#include "voice_bank.h"
#include "zg_menu.h"
#include "gc_menu_icons.h"

enum { IDS = 2048, SCREEN_TRACK_SELECT = 0x16, NONE = 0xFFFF, STOP = 1, GO = 2 };
#define TS_SELECTED 0x81A16CA8u
#define TS_PAIR_OPEN 0x803E0FFEu

int game_menu_screen(void);
uint32_t netplay_menu_work(void);
int netplay_in_session(void);
int mods_course(int n);                              /* the mod that holds course n of Zero Gravity, or -1 */
void mods_course_use(int n);                         /* 0 = none: the track's own files again */
int mods_find(const char* folder);
const char* mods_base_dir(void);
int menu_dynamic_word(uint8_t* out, const char* text);

/* ---- the file ---- */
typedef struct { int tex; uint32_t n; const ZgVertex* v; } Part;
typedef struct { float box[4]; uint32_t n; Part* part; } Shape;
typedef struct { uint16_t frame, child, until, pad; float m[6], tint[4]; } Key;
typedef struct { uint32_t depth, n; const Key* key; } Layer;
typedef struct { char name[24]; uint32_t frame; } Label;
typedef struct { uint32_t frame, what, to; } Script;
typedef struct { uint32_t frames, nlabel, nscript, nlayer; const Label* label; const Script* script; Layer* layer; } Clip;
typedef struct { char name[28]; uint32_t id; } Name;

static uint8_t* g_file;
static int g_state;                                  /* 0 not tried, 1 there, -1 not there */
static Shape* g_shape[IDS];
static Clip* g_clip[IDS];
static const Name* g_name;
static uint32_t g_nname;
static struct { uint32_t w, h; const uint8_t* px; int tex; } g_pic[32];
static struct { uint32_t w, h; const uint8_t* cover; int tex; } g_text[24];      /* 0-15: what the courses are like, 16: the map's line */
static uint32_t g_ntext;
static int g_song;

static int id_of(const char* name) {
    for (uint32_t i = 0; i < g_nname; i++) if (!strcmp(g_name[i].name, name)) return (int)g_name[i].id;
    return NONE;
}

static int load(void) {
    if (g_state) return g_state > 0;
    g_state = -1;
    char path[600];
    const int mod = mods_find("Zero Gravity Menu");
    if (mod < 0) return 0;
    int courses = 0;
    for (int n = 1; n <= 16; n++) courses += mods_course(n) >= 0;
    if (!courses) return 0;
    snprintf(path, sizeof path, "%s/Zero Gravity Menu/menu.zgm", mods_base_dir());
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    g_file = size > 20 && size < (64L << 20) ? malloc((size_t)size) : NULL;
    const int ok = g_file && fread(g_file, 1, (size_t)size, f) == (size_t)size && !memcmp(g_file, "ZGM1", 4);
    fclose(f);
    if (!ok) { free(g_file); g_file = NULL; rt_log("[zgmenu] %s cannot be used", path); return 0; }
    const uint8_t* p = g_file + 4, * const end = g_file + size;
    uint32_t n[4];
    memcpy(n, p, 16); p += 16;
#define NEED(k) do { if ((uint64_t)(end - p) < (uint64_t)(k)) goto bad; } while (0)
    if (n[0] > 32u) goto bad;
    for (uint32_t i = 0; i < n[0]; i++) {
        NEED(8);
        memcpy(&g_pic[i].w, p, 8); p += 8;
        NEED((uint64_t)g_pic[i].w * g_pic[i].h * 4u);
        g_pic[i].px = p; g_pic[i].tex = -1;
        p += (size_t)g_pic[i].w * g_pic[i].h * 4u;
    }
    for (uint32_t i = 0; i < n[1]; i++) {
        uint32_t id, parts;
        NEED(24);
        memcpy(&id, p, 4);
        if (id >= IDS) goto bad;
        Shape* s = g_shape[id] = calloc(1, sizeof *s);
        memcpy(s->box, p + 4, 16); memcpy(&parts, p + 20, 4); p += 24;
        if (parts > 64u) goto bad;
        s->n = parts;
        s->part = calloc(parts ? parts : 1, sizeof *s->part);
        for (uint32_t k = 0; k < parts; k++) {
            NEED(8);
            memcpy(&s->part[k].tex, p, 4); memcpy(&s->part[k].n, p + 4, 4); p += 8;
            NEED((uint64_t)s->part[k].n * sizeof(ZgVertex));
            s->part[k].v = (const ZgVertex*)p;
            p += s->part[k].n * sizeof(ZgVertex);
        }
    }
    for (uint32_t i = 0; i < n[2]; i++) {
        uint32_t h[5];
        NEED(20);
        memcpy(h, p, 20); p += 20;
        if (h[0] >= IDS || h[4] > 512u) goto bad;
        Clip* c = g_clip[h[0]] = calloc(1, sizeof *c);
        c->frames = h[1]; c->nlabel = h[2]; c->nscript = h[3]; c->nlayer = h[4];
        NEED((uint64_t)h[2] * sizeof(Label) + (uint64_t)h[3] * sizeof(Script));
        c->label = (const Label*)p; p += h[2] * sizeof(Label);
        c->script = (const Script*)p; p += h[3] * sizeof(Script);
        c->layer = calloc(h[4] ? h[4] : 1, sizeof *c->layer);
        for (uint32_t k = 0; k < h[4]; k++) {
            NEED(8);
            memcpy(&c->layer[k].depth, p, 8); p += 8;
            NEED((uint64_t)c->layer[k].n * sizeof(Key));
            c->layer[k].key = (const Key*)p; p += c->layer[k].n * sizeof(Key);
        }
    }
    NEED((uint64_t)n[3] * sizeof(Name));
    g_name = (const Name*)p; g_nname = n[3];
    p += n[3] * sizeof(Name);
    NEED(4);
    memcpy(&g_ntext, p, 4); p += 4;
    if (g_ntext > 24u) goto bad;
    for (uint32_t i = 0; i < g_ntext; i++) {
        NEED(8);
        memcpy(&g_text[i].w, p, 8); p += 8;
        NEED((uint64_t)g_text[i].w * g_text[i].h);
        g_text[i].cover = p; g_text[i].tex = -1;
        p += (g_text[i].w * g_text[i].h + 3u) & ~3u;
    }
    if (id_of("_Trackselect") == NONE || id_of("_Trackselect_free") == NONE) goto bad;
    snprintf(path, sizeof path, "%s/Zero Gravity Menu/menu.wav", mods_base_dir());
    g_song = voice_bank_song_load(path, -2.0f);
    rt_log("[zgmenu] Zero Gravity's Course Select is ready: %u pictures, %u clips, %d courses%s", n[0], n[2], courses, g_song ? "" : ", no song");
    g_state = 1;
    return 1;
bad:
    rt_log("[zgmenu] %s is damaged", path);
    return 0;
}

/* ---- clips that play ---- */
enum { NODES = 512, KIDS = 96 };
typedef struct { uint16_t clip, frame, halt, used; int16_t kid[KIDS]; uint16_t from[KIDS], what[KIDS]; } Node;    /* kid: a node per layer, or -1 */
static Node g_node[NODES];
static int g_map = -1, g_free = -1, g_ground = -1;   /* g_ground: the blueprint behind it all */
static int g_area = 1, g_side;                       /* 1-8; 0 / 1 = the place's first / second course */

/* the slots Zero Gravity's program fills itself (names rep..., all hold `dummy`) */
static int stand_in(int id, int root) {
    static char kind[IDS];                           /* 0 not looked at, 1 plain, else the slot */
    static int rep[IDS];
    if (id < 0 || id >= IDS) return id;
    if (!kind[id]) {
        kind[id] = 1;
        for (uint32_t i = 0; i < g_nname; i++) {
            int a, b;
            if ((int)g_name[i].id == id && sscanf(g_name[i].name, "rep%2d_%2d", &a, &b) == 2) { kind[id] = 2; rep[id] = a * 100 + b; }
        }
    }
    if (kind[id] == 1) return id;
    const int a = rep[id] / 100, b = rep[id] % 100;
    char want[28];
    if (a == 1 && root == 1) snprintf(want, sizeof want, "img_%dst_01", g_area + 8);        /* the place's second course */
    else if (a == 1) snprintf(want, sizeof want, "Announce_%s", b == 1 ? "select" : "back");
    else if (a == 18 || a == 19) snprintf(want, sizeof want, "st_img_%dst", b);
    else if (a >= 9 && a <= 16) snprintf(want, sizeof want, "st_yajirushi");
    else return NONE;
    return id_of(want);
}

static int node_new(int clip) {
    for (int i = 0; i < NODES; i++)
        if (!g_node[i].used) {
            memset(&g_node[i], 0, sizeof g_node[i]);
            g_node[i].used = 1;
            g_node[i].clip = (uint16_t)clip;
            for (int k = 0; k < KIDS; k++) g_node[i].kid[k] = -1;
            return i;
        }
    return -1;
}
static void node_free(int i) {
    if (i < 0) return;
    for (int k = 0; k < KIDS; k++) node_free(g_node[i].kid[k]);
    g_node[i].used = 0;
}
/* what lies on a layer now: the key, and the frame it came at */
static const Key* layer_now(const Layer* l, uint32_t frame, uint32_t* from) {
    const Key* now = NULL;
    for (uint32_t i = 0; i < l->n && l->key[i].frame <= frame; i++) {
        const Key* k = &l->key[i];
        if (k->child == NONE) now = NULL;
        else {
            if (!now || now->child != k->child) *from = k->frame;
            now = k;
        }
    }
    return now;
}
static void node_build(int i, int root) {
    Node* n = &g_node[i];
    const Clip* c = g_clip[n->clip];
    for (uint32_t l = 0; l < c->nlayer && l < KIDS; l++) {
        uint32_t from = 0;
        const Key* k = layer_now(&c->layer[l], n->frame, &from);
        const int child = k ? stand_in(k->child, root) : NONE;
        const int is_clip = child < IDS && g_clip[child] != NULL;
        if (n->kid[l] >= 0 && (!is_clip || n->what[l] != child || n->from[l] != from)) { node_free(n->kid[l]); n->kid[l] = -1; }
        if (is_clip && n->kid[l] < 0) {
            n->what[l] = (uint16_t)child; n->from[l] = (uint16_t)from;
            n->kid[l] = (int16_t)node_new(child);
            if (n->kid[l] >= 0) node_build(n->kid[l], root);
        }
    }
}
static void node_go(int i, const char* label, int offset, int root) {
    if (i < 0) return;
    const Clip* c = g_clip[g_node[i].clip];
    for (uint32_t k = 0; k < c->nlabel; k++)
        if (!strcmp(c->label[k].name, label)) { g_node[i].frame = (uint16_t)(c->label[k].frame + (uint32_t)offset); g_node[i].halt = 0; node_build(i, root); return; }
}
static void node_tick(int i, int root) {
    if (i < 0) return;
    Node* n = &g_node[i];
    const Clip* c = g_clip[n->clip];
    for (int k = 0; k < KIDS; k++) if (n->kid[k] >= 0) node_tick(n->kid[k], root);
    if (n->halt || c->frames <= 1) return;
    uint32_t next = (n->frame + 1u) % c->frames;
    for (uint32_t k = 0; k < c->nscript; k++)
        if (c->script[k].frame == n->frame) { if (c->script[k].what == STOP) return; next = c->script[k].to; }
    n->frame = (uint16_t)next;
    node_build(i, root);
}
static int label_frame(int i, const char* label) {
    const Clip* c = g_clip[g_node[i].clip];
    for (uint32_t k = 0; k < c->nlabel; k++) if (!strcmp(c->label[k].name, label)) return (int)c->label[k].frame;
    return -1;
}

/* ---- the triangles ---- */
static ZgVertex* g_v;
static uint32_t g_nv, g_cap_v;
static ZgBatch g_b[1024];
static uint32_t g_nb;
static int g_white = -1;

static void batch(int tex, int wide) {
    if (g_nb && g_b[g_nb - 1].tex == tex && g_b[g_nb - 1].wide == wide) return;
    if (g_nb == sizeof g_b / sizeof g_b[0]) return;
    g_b[g_nb++] = (ZgBatch){tex, g_nv, 0, wide};
}
static void vertex(ZgVertex v) {
    if (g_nv == g_cap_v) {
        g_cap_v = g_cap_v * 2 + 8192;
        g_v = realloc(g_v, g_cap_v * sizeof *g_v);
        if (!g_v) rt_fatal("out of memory (menu)");
    }
    g_v[g_nv++] = v;
    g_b[g_nb - 1].count++;
}
static ZgVertex between(ZgVertex a, ZgVertex b, float t) {
    ZgVertex o = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.u + (b.u - a.u) * t, a.v + (b.v - a.v) * t, {0}};
    for (int k = 0; k < 4; k++) o.c[k] = (uint8_t)((float)a.c[k] + ((float)b.c[k] - (float)a.c[k]) * t + 0.5f);
    return o;
}
static void triangle(const ZgVertex* t, const float* box) {
    ZgVertex p[12], q[12];
    int n = 3;
    memcpy(p, t, sizeof *t * 3);
    for (int side = 0; box && side < 4 && n; side++) {   /* a mask is a rectangle: cut along each of its sides */
        int m = 0;
        for (int i = 0; i < n; i++) {
            const ZgVertex a = p[i], b = p[(i + 1) % n];
            const float s = side < 2 ? 1.0f : -1.0f;
            const float da = s * ((side & 1 ? a.y : a.x) - box[side]), db = s * ((side & 1 ? b.y : b.x) - box[side]);
            if (da >= 0) q[m++] = a;
            if ((da >= 0) != (db >= 0)) q[m++] = between(a, b, da / (da - db));
        }
        memcpy(p, q, sizeof *q * (size_t)m);
        n = m;
    }
    for (int i = 2; i < n; i++) { vertex(p[0]); vertex(p[i - 1]); vertex(p[i]); }
}
typedef struct { float m[6]; } Mat;
static Mat mul(Mat a, const float* b) {
    return (Mat){{a.m[0] * b[0] + a.m[2] * b[1], a.m[1] * b[0] + a.m[3] * b[1], a.m[0] * b[2] + a.m[2] * b[3], a.m[1] * b[2] + a.m[3] * b[3],
                  a.m[0] * b[4] + a.m[2] * b[5] + a.m[4], a.m[1] * b[4] + a.m[3] * b[5] + a.m[5]}};
}
static void draw_shape(const Shape* s, Mat m, const float* tint, const float* box) {
    for (uint32_t i = 0; i < s->n; i++) {
        const Part* q = &s->part[i];
        batch(q->tex >= 0 ? g_pic[q->tex].tex : g_white, 0);
        for (uint32_t k = 0; k + 2 < q->n; k += 3) {
            ZgVertex t[3];
            for (int j = 0; j < 3; j++) {
                const ZgVertex v = q->v[k + (uint32_t)j];
                t[j] = v;
                t[j].x = m.m[0] * v.x + m.m[2] * v.y + m.m[4];
                t[j].y = m.m[1] * v.x + m.m[3] * v.y + m.m[5];
                for (int c = 0; c < 4; c++) t[j].c[c] = (uint8_t)fmaxf(0.0f, fminf(255.0f, (float)v.c[c] * tint[c]));
            }
            triangle(t, box);
        }
    }
}
/* the rectangle a mask covers (all of this screen's masks are upright rectangles) */
static int mask_box(int id, Mat m, float* o, int deep) {
    if (id < 0 || id >= IDS || deep > 6) return 0;
    if (g_shape[id]) {
        const float* b = g_shape[id]->box;
        for (int i = 0; i < 4; i++) {
            const float x = b[i & 1], y = b[2 + (i >> 1)], X = m.m[0] * x + m.m[2] * y + m.m[4], Y = m.m[1] * x + m.m[3] * y + m.m[5];
            o[0] = fminf(o[0], X); o[1] = fminf(o[1], Y); o[2] = fmaxf(o[2], X); o[3] = fmaxf(o[3], Y);
        }
        return 1;
    }
    int any = 0;
    if (g_clip[id])
        for (uint32_t l = 0; l < g_clip[id]->nlayer; l++) {
            const Key* k = g_clip[id]->layer[l].key;
            if (g_clip[id]->layer[l].n && !k->frame && k->child != NONE) any |= mask_box(k->child, mul(m, k->m), o, deep + 1);
        }
    return any;
}
static void draw_node(int i, Mat m, const float* tint, const float* box, int root) {
    const Node* n = &g_node[i];
    const Clip* c = g_clip[n->clip];
    float mask[4];
    uint32_t until = 0;
    for (uint32_t l = 0; l < c->nlayer && l < KIDS; l++) {
        uint32_t from = 0;
        const Key* k = layer_now(&c->layer[l], n->frame, &from);
        if (!k) continue;
        const int child = stand_in(k->child, root);
        if (child >= IDS) continue;
        const Mat mm = mul(m, k->m);
        if (k->until) {
            mask[0] = mask[1] = 1e9f; mask[2] = mask[3] = -1e9f;
            until = mask_box(child, mm, mask, 0) ? k->until : 0;
            continue;
        }
        float t[4], both[4];
        for (int q = 0; q < 4; q++) t[q] = tint[q] * k->tint[q];
        if (t[3] < 0.004f) continue;
        const float* in = box;
        if (until && c->layer[l].depth <= until) {
            in = mask;
            if (box) {
                for (int q = 0; q < 4; q++) both[q] = q < 2 ? fmaxf(box[q], mask[q]) : fminf(box[q], mask[q]);
                in = both;
            }
        }
        if (g_shape[child]) draw_shape(g_shape[child], mm, t, in);
        else if (n->kid[l] >= 0) draw_node(n->kid[l], mm, t, in, root);
    }
}
static void quad(int tex, int wide, const float (*p)[2], float u0, float v0, float u1, float v1, const uint8_t (*c)[4]) {
    batch(tex, wide);
    ZgVertex q[4];
    for (int i = 0; i < 4; i++) {                    /* 0 top left, 1 top right, 2 bottom right, 3 bottom left */
        q[i] = (ZgVertex){p[i][0], p[i][1], i == 1 || i == 2 ? u1 : u0, i >= 2 ? v1 : v0, {0}};
        memcpy(q[i].c, c[i], 4);
    }
    vertex(q[0]); vertex(q[1]); vertex(q[2]); vertex(q[0]); vertex(q[2]); vertex(q[3]);
}
static void plate(int tex, int wide, float x0, float y0, float x1, float y1, const uint8_t col[4]) {
    const float p[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    uint8_t c[4][4];
    for (int i = 0; i < 4; i++) memcpy(c[i], col, 4);
    quad(tex, wide, p, 0, 0, 1, 1, c);
}

/* ---- the menu ---- */
enum { CLOSED, OPENING, MAP, PICK, BACK, CHOSEN, STARTING, LEAVING, CLOSING };
static volatile int g_mode;                          /* the drawing thread's; the game thread reads it */
static volatile uint32_t g_pressed;                  /* buttons of the players, waiting for the menu */
static volatile uint32_t g_press_game;               /* what the game hears while the menu covers it */
static volatile int g_on_screen;                     /* the game thread: Track Select of a Free Race is open */
static int g_t, g_clock, g_go_wait;
enum { SWEEP = 26, B_LEFT = 1, B_RIGHT = 2, B_DOWN = 4, B_UP = 8, B_R = 0x20, B_A = 0x100, B_B = 0x200 };

static void area_label(char* out, size_t n, const char* what) { snprintf(out, n, "trackselect_0%d%s", g_area, what); }

/* A course lies over Metal City only in a Free Race that came from this menu. Metal City's own records in the save (16 bytes: the
 * race and the lap in hundredths, each with who drove it) stay as they were meanwhile, and in every other menu the track is its own again. */
int mods_course_now(void);
static void metal_city_stays(void) {
    enum { RECORDS = 0x81AAD3BA };
    static uint8_t own[16];
    static int kept;
    if (!mods_course_now()) { kept = 0; return; }
    const int screen = game_menu_screen();
    /* Mode Select, Normal Race and the like; a race is 0 and 1, the screens after Track Select have higher numbers */
    if (netplay_in_session() || (screen > 1 && screen < SCREEN_TRACK_SELECT)) { mods_course_use(0); kept = 0; return; }
    for (uint32_t i = 0; i < 16u; i++) {
        const uint8_t now = ld8(RECORDS + i);
        if (!kept) own[i] = now;
        else if (now != own[i]) {
            static int said;
            if (!said++) rt_log("[zgmenu] a time of this course is not Metal City's: its record stays");
            st8(RECORDS + i, own[i]);
        }
    }
    kept = 1;
}

/* shoes_gear.c shoes_lock_pad: every reading of a controller passes here */
void zg_menu_pad(int port, uint16_t* buttons, uint8_t* stick_x, uint8_t* stick_y) {
    if (port < 0 || port > 3) return;
    static uint16_t was[4];
    static int was_dir[4];
    if (port == 0) {
        const uint32_t work = netplay_menu_work();
        const int here = game_menu_screen() == SCREEN_TRACK_SELECT && work >= 0x80000000u && work < 0x81C00000u && ld8(work + 0x0Eu) == 0 &&
                         !netplay_in_session() && load();
        g_on_screen = here;
        metal_city_stays();
    }
    const uint16_t b = *buttons, edge = (uint16_t)(b & ~was[port]);
    was[port] = b;
    const int mode = g_mode;
    if (!g_on_screen && mode != STARTING) return;
    if (mode == CLOSED) {
        if ((edge & B_R) && !ld8(TS_PAIR_OPEN)) g_pressed |= B_R;
        else if (edge & B_A) mods_course_use(0);     /* a track of Riders' own menu */
        *buttons &= (uint16_t)~B_R;
        return;
    }
    const int sx = (int)*stick_x - 128, sy = (int)*stick_y - 128;
    const int dir = sx > 50 ? B_RIGHT : sx < -50 ? B_LEFT : sy > 50 ? B_UP : sy < -50 ? B_DOWN : 0;
    if (dir != was_dir[port]) g_pressed |= (uint32_t)dir;
    was_dir[port] = dir;
    g_pressed |= edge & (B_LEFT | B_RIGHT | B_UP | B_DOWN | B_R | B_A | B_B);
    *buttons = port == 0 ? (uint16_t)g_press_game : 0;
    *stick_x = *stick_y = 128;
}

static void test_buttons(uint32_t* press) {
    static const char* e = (const char*)-1;
    if (e == (const char*)-1) e = getenv("SR_ZGMENU");
    for (const char* q = e; q && *q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
        if (atoi(q + 1) == g_clock) *press |= *q == 'R' ? B_R : *q == 'A' ? B_A : *q == 'B' ? B_B : *q == '<' ? B_LEFT : *q == '>' ? B_RIGHT : 0;
}

static void step(void) {
    static int seen;
    if (g_on_screen) g_clock = seen++;
    uint32_t press = g_pressed;
    g_pressed = 0;
    if (g_on_screen) test_buttons(&press);
    char label[32];
    const int left = (press & (B_LEFT | B_UP)) != 0, right = (press & (B_RIGHT | B_DOWN)) != 0;
    g_t++;
    if (g_ground < 0 && id_of("_titlebg") != NONE && (g_ground = node_new(id_of("_titlebg"))) >= 0) node_build(g_ground, 0);
    if (g_ground >= 0) node_tick(g_ground, 0);
    if (g_map >= 0) node_tick(g_map, 0);
    if (g_free >= 0 && !(g_mode == MAP || g_mode == OPENING)) node_tick(g_free, 1);
    if (g_song && g_mode >= OPENING && g_mode <= STARTING) voice_bank_sound_keep(0, g_song);
    if (!g_on_screen && g_mode != CLOSED && g_mode != STARTING && g_mode != LEAVING) { g_mode = CLOSING; g_t = SWEEP; }
    switch (g_mode) {
    case CLOSED:
        if (!(press & B_R) || !g_on_screen) return;
        for (int i = 0; i < 32; i++)
            if (g_pic[i].px && g_pic[i].tex < 0) {
                uint8_t* px = malloc((size_t)g_pic[i].w * g_pic[i].h * 4u);
                if (px) { memcpy(px, g_pic[i].px, (size_t)g_pic[i].w * g_pic[i].h * 4u); g_pic[i].tex = gx_texture_from_rgba(g_pic[i].w, g_pic[i].h, px); }
            }
        node_free(g_map); node_free(g_free);
        g_map = node_new(id_of("_Trackselect")); g_free = node_new(id_of("_Trackselect_free"));
        if (g_map < 0 || g_free < 0) return;
        node_build(g_map, 0); node_build(g_free, 1);
        g_node[g_map].halt = 1;                      /* its own beginning waits for the sweep */
        g_mode = OPENING; g_t = 0; g_side = 0;
        rt_log("[zgmenu] opened");
        break;
    case OPENING:
        if (g_t == SWEEP / 2) { g_node[g_map].halt = 0; g_node[g_map].frame = 10; node_build(g_map, 0); }     /* nothing shows before */
        if (g_node[g_map].frame >= 30 && g_node[g_map].frame < 34 && g_t > SWEEP / 2) {     /* the script of frame 30: to the place chosen last */
            area_label(label, sizeof label, "a");
            node_go(g_map, label, 0, 0);
            g_mode = MAP;
        }
        break;
    case MAP:
        if (press & (B_B | B_R)) { g_mode = CLOSING; g_t = 0; break; }
        if (left != right) {
            g_area = left ? (g_area + 6) % 8 + 1 : g_area % 8 + 1;
            area_label(label, sizeof label, "a");
            node_go(g_map, label, 0, 0);
        } else if (press & B_A) {
            g_side = 0;
            area_label(label, sizeof label, "c");
            node_go(g_free, label, 0, 1);
            g_mode = PICK; g_t = 0;
        }
        break;
    case PICK:
        if (g_t < 11) break;                         /* it is still coming in */
        if (press & B_R) { g_mode = CLOSING; g_t = 0; break; }
        if (press & B_B) {
            area_label(label, sizeof label, "f");
            node_go(g_free, label, 0, 1);
            g_mode = BACK; g_t = 0;
        } else if (left != right) {
            g_side ^= 1;
            area_label(label, sizeof label, g_side ? "e" : "d");
            node_go(g_free, label, 0, 1);
        } else if (press & B_A) {
            if (mods_course(g_area + 8 * g_side) < 0) { rt_log("[zgmenu] course %d is not installed", g_area + 8 * g_side); break; }
            area_label(label, sizeof label, g_side ? "e" : "d");
            node_go(g_free, label, 1, 1);            /* past its stop: the picture flashes */
            g_mode = CHOSEN; g_t = 0;
        }
        break;
    case BACK:
        if (g_t >= 6) { node_go(g_free, "trackselect_00", 0, 1); g_mode = MAP; }
        break;
    case CHOSEN:
        area_label(label, sizeof label, g_side ? "e" : "d");
        if ((int)g_node[g_free].frame >= label_frame(g_free, label) + 12) {
            g_node[g_free].halt = 1;
            mods_course_use(g_area + 8 * g_side);
            rt_log("[zgmenu] course %d chosen", g_area + 8 * g_side);
            g_mode = STARTING; g_t = 0; g_go_wait = 0;
        }
        break;
    case STARTING: {                                 /* the game underneath: to Metal City and A, a press every half second */
        if (!g_on_screen) { g_press_game = 0; g_mode = LEAVING; g_t = 0; break; }
        const int cur = (int)ld32(TS_SELECTED), open = ld8(TS_PAIR_OPEN) != 0, pair = (cur - 1) % 8 + 1;
        g_go_wait = (g_go_wait + 1) % 30;
        g_press_game = g_go_wait >= 4 ? 0 : open ? (cur == 1 ? B_A : B_UP) : pair > 1 ? B_LEFT : B_A;
        if (g_t > 900) { rt_log("[zgmenu] the game did not take the course"); g_press_game = 0; g_mode = CLOSING; g_t = 0; }
        break;
    }
    case LEAVING:
    case CLOSING:
        if (g_t >= SWEEP) {
            node_free(g_map); node_free(g_free);
            g_map = g_free = -1;
            g_mode = CLOSED;
            g_press_game = 0;
        }
        break;
    default: break;
    }
}
/* gravity.c gravity_music: the game's own song is silent while this one plays */
int zg_menu_song(void) { return g_song && g_mode >= OPENING && g_mode <= STARTING; }

/* a word in the game's own menu letters */
static int word(const char* text) {
    static struct { char text[24]; int tex; } known[8];
    for (int i = 0; i < 8; i++) {
        if (!strcmp(known[i].text, text)) return known[i].tex;
        if (known[i].text[0]) continue;
        uint8_t* px = calloc(196 * 24, 4);
        if (!px || !menu_dynamic_word(px, text)) { free(px); return -1; }
        snprintf(known[i].text, sizeof known[i].text, "%s", text);
        return known[i].tex = gx_texture_from_rgba(196, 24, px);
    }
    return -1;
}
/* one of the disc's own lines of text, white with a dark shadow; scale: 640 x 480 points for one of its own */
static void text(uint32_t k, float x, float y, float scale, float alpha) {
    if (k >= g_ntext) return;
    const uint32_t n = g_text[k].w * g_text[k].h;
    if (g_text[k].tex < 0) {
        uint8_t* px = malloc((size_t)n * 4u);
        if (!px) return;
        for (uint32_t i = 0; i < n; i++) { px[4 * i] = px[4 * i + 1] = px[4 * i + 2] = 255; px[4 * i + 3] = g_text[k].cover[i]; }
        g_text[k].tex = gx_texture_from_rgba(g_text[k].w, g_text[k].h, px);
    }
    const float w = (float)g_text[k].w * scale, h = (float)g_text[k].h * scale;
    const uint8_t dark[4] = {0, 20, 40, (uint8_t)(200.0f * alpha)}, white[4] = {255, 255, 255, (uint8_t)(255.0f * alpha)};
    plate(g_text[k].tex, 0, x + 1.2f, y + 1.2f, x + w + 1.2f, y + h + 1.2f, dark);
    plate(g_text[k].tex, 0, x, y, x + w, y + h, white);
}
static int icon(int k) {
    static int tex[3] = {-1, -1, -1};
    static const struct { int w, h; const unsigned char* px; } src[3] = {
        {GC_A_W, GC_A_H, k_gc_a_rgba}, {GC_B_W, GC_B_H, k_gc_b_rgba}, {GC_R_W, GC_R_H, k_gc_r_rgba}};
    if (tex[k] < 0) {
        uint8_t* px = malloc((size_t)src[k].w * src[k].h * 4u);
        if (px) { memcpy(px, src[k].px, (size_t)src[k].w * src[k].h * 4u); tex[k] = gx_texture_from_rgba((uint32_t)src[k].w, (uint32_t)src[k].h, px); }
    }
    return tex[k];
}
/* the game's own buttons (user, 2026-12-27: "try to use the vanilla GameCube button icons"), as the menu below shows them; the pack's
 * picture stands in for one that is not on the screen */
static struct { int have, tex; float uv[4]; } g_own[3];
void zg_menu_button(int k, int tex, float u0, float v0, float u1, float v1) {
    g_own[k].have = 1; g_own[k].tex = tex;
    g_own[k].uv[0] = u0; g_own[k].uv[1] = v0; g_own[k].uv[2] = u1; g_own[k].uv[3] = v1;
}
int zg_menu_there(void) { return g_on_screen || g_mode != CLOSED; }
static void button(int k, float x, float y, float h, const char* text, uint8_t alpha) {
    const uint8_t c[4] = {255, 255, 255, alpha};
    const float w = h * (k == 0 ? (float)GC_A_W / GC_A_H : k == 1 ? (float)GC_B_W / GC_B_H : (float)GC_R_W / GC_R_H);
    if (g_own[k].have) {                             /* as large as in the title band: 24 x 22 */
        const float cx = x + 0.5f * w, p[4][2] = {{cx - 12, y - 11}, {cx + 12, y - 11}, {cx + 12, y + 11}, {cx - 12, y + 11}}, *q = g_own[k].uv;
        uint8_t all[4][4];
        for (int i = 0; i < 4; i++) memcpy(all[i], c, 4);
        quad(g_own[k].tex, 0, p, q[0], q[1], q[2], q[3], all);
    }
    const int t = g_own[k].have ? -1 : icon(k);
    if (t >= 0) plate(t, 0, x, y - 0.5f * h, x + w, y + 0.5f * h, c);
    const int s = text ? word(text) : -1;
    if (s >= 0) plate(s, 0, x + w + 4.0f, y - 10.0f, x + w + 4.0f + 196.0f * 20.0f / 24.0f, y + 10.0f, c);
}
/* the hint on Track Select, on a plate of its own in the text bar (user, 2026-12-30: at the bottom edge it was easily missed); the panels above move when there is a CPU Difficulty button */
static void hint(void) {
    static unsigned beat;
    const float b = 0.5f + 0.5f * sinf((float)(beat++ % 360u) * 0.0698f), x0 = 412.0f, x1 = 624.0f, y0 = 394.0f, y1 = 435.0f, lean = 14.0f, y = 0.5f * (y0 + y1);
    const uint8_t edge[4] = {(uint8_t)(90.0f + 165.0f * b), (uint8_t)(215.0f + 40.0f * b), 255, 255}, deep[4] = {6, 26, 72, 235}, all[4] = {255, 255, 255, 255};
    for (int k = 0; k < 2; k++) {
        const float g = k ? 0.0f : 2.5f, p[4][2] = {{x0 + lean - g, y0 - g}, {x1 + lean + g - 14.0f, y0 - g}, {x1 + g - 14.0f, y1 + g}, {x0 - g, y1 + g}};
        uint8_t c[4][4];
        for (int i = 0; i < 4; i++) memcpy(c[i], k ? deep : edge, 4);
        quad(g_white, 0, p, 0, 0, 1, 1, c);
    }
    const int t = icon(2), s = word("Gravity Stages");
    const float h = 30.0f, w = h * (float)GC_R_W / GC_R_H;
    if (t >= 0) plate(t, 0, x0 + 14.0f, y - 0.5f * h, x0 + 14.0f + w, y + 0.5f * h, all);
    if (s >= 0) plate(s, 0, x0 + 20.0f + w, y - 13.0f, x0 + 20.0f + w + 196.0f * 26.0f / 24.0f, y + 13.0f, all);
}
static float ease(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3.0f - 2.0f * t); }

int zg_menu_picture(ZgPicture* out) {
    if (!g_on_screen && g_mode == CLOSED) return 0;
    if (g_white < 0) {
        uint8_t* px = malloc(8 * 8 * 4);
        if (!px) return 0;
        memset(px, 255, 8 * 8 * 4);
        g_white = gx_texture_from_rgba(8, 8, px);
    }
    step();
    g_nv = g_nb = 0;
    const int mode = g_mode;
    if (mode == CLOSED) {
        if (!g_on_screen) return 0;
        hint();
    } else {
        /* the sweep: slanting bars grow one after another from the left, each with a bright edge; the other way on leaving */
        enum { BARS = 12 };
        const int out_ = mode == CLOSING || mode == LEAVING, in = mode == OPENING;
        const float t = in ? (float)g_t : out_ ? (float)(SWEEP - g_t) : 1000.0f, pitch = 1280.0f / BARS, slant = 90.0f;
        const float full = in ? ease(((float)g_t - 16.0f) / 10.0f) : out_ ? ease(1.0f - (float)g_t / 8.0f) : 1.0f;
        const uint8_t dark[4] = {3, 10, 28, 255}, deep[4] = {4, 34, 66, 255};
        if (full >= 1.0f && !in && !out_) {
            const float p[4][2] = {{-640, 0}, {1280, 0}, {1280, 480}, {-640, 480}};
            uint8_t c[4][4];
            for (int i = 0; i < 4; i++) memcpy(c[i], i < 2 ? dark : deep, 4);
            quad(g_white, 1, p, 0, 0, 1, 1, c);
        } else
            for (int i = 0; i < BARS + 1; i++) {
                const float grow = ease((t - (float)i * 1.1f) / 10.0f);
                if (grow <= 0.0f) continue;
                const float x = -320.0f - slant + pitch * (float)i, w = (pitch + 1.0f) * grow;
                const float p[4][2] = {{x + slant, 0}, {x + slant + w, 0}, {x + w, 480}, {x, 480}};
                const uint8_t c[4][4] = {{3, 10, 28, 255}, {3, 10, 28, 255}, {4, 34, 66, 255}, {4, 34, 66, 255}};
                quad(g_white, 1, p, 0, 0, 1, 1, c);
                if (grow < 1.0f) {
                    const uint8_t a = (uint8_t)(255.0f * (1.0f - grow)), e[4][4] = {{120, 245, 255, a}, {120, 245, 255, a}, {40, 160, 255, a}, {40, 160, 255, a}};
                    const float q[4][2] = {{x + slant + w - 7.0f, 0}, {x + slant + w + 3.0f, 0}, {x + w + 3.0f, 480}, {x + w - 7.0f, 480}};
                    quad(g_white, 1, q, 0, 0, 1, 1, e);
                }
            }
        if (full > 0.0f) {
            static uint32_t drift;
            drift++;
            const float soft[4] = {1, 1, 1, full};
            if (g_ground >= 0) draw_node(g_ground, (Mat){{1, 0, 0, 1, 0, 0}}, soft, NULL, 0);
            for (int i = 0; g_ground < 0 && i < 5; i++) {      /* an older menu.zgm: slow bands of light */
                const float x = fmodf((float)i * 410.0f + (float)(drift % 100000u) * (0.35f + 0.11f * (float)i), 2050.0f) - 700.0f;
                const uint8_t a = (uint8_t)(16.0f * full), c[4][4] = {{70, 190, 255, 0}, {70, 190, 255, a}, {70, 190, 255, a}, {70, 190, 255, 0}};
                const float p[4][2] = {{x + slant, 0}, {x + slant + 120.0f, 0}, {x + 120.0f, 480}, {x, 480}};
                quad(g_white, 1, p, 0, 0, 1, 1, c);
            }
            const float tint[4] = {1, 1, 1, full};
            const Mat one = {{1, 0, 0, 1, 0, 0}};
            if (g_map >= 0) draw_node(g_map, one, tint, NULL, 0);
            if (g_free >= 0 && mode != MAP && !in) draw_node(g_free, one, tint, NULL, 1);
            /* the words Zero Gravity's program writes: what the chosen course is like, on the bar; a line under the map */
            static float shown;
            const int pick = mode == PICK || mode == CHOSEN || mode == STARTING || (out_ && g_free >= 0 && g_node[g_free].frame > 13);
            shown = pick ? fminf(1.0f, shown + (g_t > 9 || shown > 0.0f ? 0.12f : 0.0f)) : 0.0f;
            if (pick) text((uint32_t)(g_area - 1 + 8 * g_side), 66.0f, 281.0f, 0.66f, shown * full);
            else if (mode != BACK || g_t > 12) text(16, 70.0f, 330.0f, 0.8f, full);     /* the panel goes first */
            const uint8_t a = (uint8_t)(255.0f * full);
            button(0, 352.0f, 58.0f, 20.0f, NULL, a);
            button(1, 481.0f, 58.0f, 18.0f, NULL, a);
            button(2, 30.0f, 461.0f, 21.0f, "Riders Stages", a);
        }
    }
    out->v = g_v; out->b = g_b; out->nb = g_nb;
    return g_nb != 0;
}
