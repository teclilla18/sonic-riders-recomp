/* gx_render.c: Party Race's row of party.c, made of the menu's own pieces of the same frame.
 * The Normal Race page (640 x 480): a box 38..318 x 160..292 with three rows 38 apart (plates 256 x 32 at x 46, words 196 x 24 at x 78).
 * With the fourth row the box is 38 higher: Free Race 19 up, Party Race in Time Attack's old place less 19, the two below it 19 down. */
#include "party.h"
static int party_word(int which, float* wide, float* scale, int sheet) {   /* "Party Race", made once: the rows' own large letters out of their sheet
                                                                            * (mode_word_pixels); without them the menu font's small ones, drawn larger */
    static const char* const text[1] = {"Party Race"};
    static int tex[1], small[1]; static float w[1];
    if (!tex[which]) {
        uint8_t* gx_mode_original_sheet(void);
        int menu_dynamic_word(uint8_t* out, const char* text);
        uint8_t* px = calloc(196 * 24, 4);
        if (!px) return -1;
        GxTexture* t = gx_texture_get(sheet);
        uint8_t* original = NULL;
        if (!t || !t->rgba || t->bc7_levels || t->is_replacement || t->width != 512 || t->height != 512) original = gx_mode_original_sheet();
        int ok = (original || (t && t->rgba)) && mode_word_pixels(px, original ? original : t->rgba, text[which]);
        free(original);
        if (!ok) {
            memset(px, 0, 196 * 24 * 4);
            if (!menu_dynamic_word(px, text[which])) { free(px); return -1; }
            small[which] = 1;
            static uint8_t ink[24][196];
            for (int y = 0; y < 24; y++) for (int x = 0; x < 196; x++) ink[y][x] = y < 19 && px[4 * (196 * y + x)] ? px[4 * (196 * y + x) + 3] : 0;
            for (int y = 0; y < 24; y++) for (int x = 0; x < 196; x++) {
                int edge = 0;
                for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
                    if (y + dy < 0 || y + dy > 23 || x + dx < 0 || x + dx > 195) continue;
                    const int r = dx * dx + dy * dy, a = r <= 2 ? ink[y + dy][x + dx] : r <= 5 ? ink[y + dy][x + dx] / 2 : 0;
                    if (a > edge) edge = a;
                }
                uint8_t* q = px + 4 * (196 * y + x);
                q[0] = q[1] = q[2] = ink[y][x]; q[3] = (uint8_t)(ink[y][x] > edge ? ink[y][x] : edge);
            }
        }
        w[which] = 0;
        for (int y = 0; y < 24; y++) for (int x = 0; x < 196; x++) if (px[4 * (196 * y + x) + 3] && (float)x > w[which]) w[which] = (float)x;
        tex[which] = gx_texture_from_rgba(196, 24, px) + 1;  /* keeps px */
    }
    *wide = w[which]; *scale = small[which] ? 1.5f : 1.0f;
    return tex[which] - 1;
}
static float party_base(GxFrame* f, const VoteBase* B) { const float v = f->verts[f->idx[f->cmds[B->cmd].a]].col[0][0]; return v > 0.01f ? v : 1.0f; }
/* a piece again at another place (pixels), its colour times k */
static void party_put(GxFrame* f, const VoteBase* B, float dx, float dy, float k) {
    const float col[4] = {k, k, k, 1.0f};
    vote_copy(f, B, B->b[0] + dx / 320.0f, B->b[1] + dx / 320.0f, B->b[2] - dy / 240.0f, B->b[3] - dy / 240.0f, B->u0, B->v0, B->u1, B->v1, -1, col);
}
static void party_menu_frame(GxFrame* f) {
    int sel = 0;
    if (party_menu_state(&sel) != 1) return;
    cpu_menu_dump(f, 11, sel);
    enum { MOST = 32, PLATE = 1, WORD, GLOW, BOX, TOP, BOTTOM, SIDE };
    VoteBase part[MOST]; int what[MOST], row[MOST];
    unsigned n = 0; int insert = -1, cu = -1, ct = -1, si = -1;
    VoteBase plate[3] = {{-1}, {-1}, {-1}}, word[3] = {{-1}, {-1}, {-1}};
    for (uint32_t i = 0; i < f->ncmds; i++) {
        GxCmd* c = &f->cmds[i];
        if (c->type == GXC_STATE) { cu = (int)c->a; ct = (int)c->b; si = (int)i; continue; }
        if (c->type != GXC_DRAW || cu < 0 || ct < 0 || c->b != 6) continue;
        const GxUniforms* u = &f->unis[cu];
        if (u->xfr[0x26] == 0) continue;
        VoteBase me = {(int)i, si};
        ov_bbox(f, c, u, &f->xtabs[ct], me.b);
        vote_uv(f, c, &me.u0, &me.v0, &me.u1, &me.v1);
        const float x0 = (me.b[0] + 1) * 320, x1 = (me.b[1] + 1) * 320, y0 = (1 - me.b[3]) * 240, y1 = (1 - me.b[2]) * 240;
        const int flat = !gx_texture_get(c->tex[0]);
        int k = 0, r = -1;
        if (!(x0 > 30 && x1 < 325 && y0 > 150 && y1 < 300)) continue;
        if (vote_tex_size(c, 256, 32)) { k = PLATE; r = (int)((y0 - 172.0f) / 38.0f + 0.5f); if (r < 0 || r > 2 || fabsf(y0 - 172.0f - 38.0f * (float)r) > 1.0f) return; plate[r] = me; }
        else if (vote_tex_size(c, 512, 512) && vote_near(me.u1, 0.383f)) { k = WORD; r = vote_near(me.v0, 0.281f) ? 0 : vote_near(me.v0, 0.328f) ? 1 : vote_near(me.v0, 0.375f) ? 2 : -1; if (r < 0) return; word[r] = me; }
        else if (flat && x1 - x0 > 250 && y1 - y0 > 100) k = BOX;
        else if (flat && y1 - y0 < 2.5f) k = y0 < 200 ? TOP : BOTTOM;
        else if (flat && x1 - x0 < 2.5f) k = SIDE;
        else if (flat && y1 - y0 < 20 && x1 - x0 > 60) { k = GLOW; r = (int)((y0 - 174.0f) / 38.0f + 0.5f); }
        else continue;
        if (n >= MOST) return;
        what[n] = k; row[n] = r; part[n++] = me; insert = (int)i + 1;
    }
    if (plate[0].cmd < 0 || plate[1].cmd < 0 || plate[2].cmd < 0 || word[0].cmd < 0 || word[1].cmd < 0 || word[2].cmd < 0) return;   /* the rows have not slid in yet */
    float ww, ws;
    const int name = party_word(0, &ww, &ws, (int)f->cmds[word[0].cmd].tex[0]);
    if (name < 0) return;
    g_mode_nlater = 0;
    int lit = 0;                                            /* the row the game lights */
    for (int r = 1; r < 3; r++) if (party_base(f, &plate[r]) > party_base(f, &plate[lit])) lit = r;
    for (unsigned i = 0; i < n; i++) {                     /* Free Race 19 up, the two below it 19 down, the box round all four */
        const VoteBase* B = &part[i];
        const float x0 = (B->b[0] + 1) * 320, x1 = (B->b[1] + 1) * 320, white[4] = {1, 1, 1, 1};
        const int r = row[i], dim = sel && r == 0;
        switch (what[i]) {
        case BOX:    vote_copy(f, B, VX(x0), VX(x1), VY(311.0f), VY(141.0f), 0, 0, 0, 0, -1, white); break;
        case TOP:    party_put(f, B, 0, -19.0f, 1.0f); break;
        case BOTTOM: party_put(f, B, 0, 19.0f, 1.0f); break;
        case SIDE:   vote_copy(f, B, VX(x0), VX(x1), VY(312.0f), VY(141.0f), 0, 0, 0, 0, -1, white); break;
        case PLATE:  party_put(f, B, 0, r ? 19.0f : -19.0f, dim ? 0.19f / party_base(f, B) : 1.0f); break;
        case WORD:   party_put(f, B, 0, r ? 19.0f : -19.0f, dim ? 0.58f / party_base(f, B) : 1.0f); break;
        default: break;
        }
    }
    {   /* Party Race's own row, between Free Race and Time Attack */
        const float k = 1.0f / party_base(f, &word[0]), c1 = (sel ? 1.0f : 0.58f) * k, col[4] = {c1, c1, c1, 1.0f};
        const float wx = (word[0].b[0] + 1) * 320, mid = 191.0f + 15.0f;
        party_put(f, &plate[0], 0, 191.0f - (1 - plate[0].b[3]) * 240, (sel ? 1.0f : 0.19f) / party_base(f, &plate[0]));
        vote_copy(f, &word[0], VX(wx), VX(wx + 196.0f * ws), VY(mid + 12.0f * ws), VY(mid - 12.0f * ws), 0, 0, 1, 1, name, col);
    }
    for (unsigned i = 0; i < n; i++)                       /* the glow of the lit row, over the words as in the game */
        if (what[i] == GLOW) party_put(f, &part[i], 0, sel ? 19.0f : lit ? 19.0f : -19.0f, 1.0f);
    for (unsigned i = 0; i < n; i++) f->cmds[part[i].cmd].b = 0;  /* after the copies were taken */
    unsigned order[96], m = g_mode_nlater;
    if (m > 96) m = 96;
    for (unsigned i = 0; i < m; i++) order[i] = i;
    uint32_t ntail = f->ncmds - (uint32_t)insert;           /* right after the last piece: fades stay on top */
    GxCmd* tail = malloc(sizeof(GxCmd) * (ntail + 1u));
    if (!tail) { g_mode_nlater = 0; return; }
    memcpy(tail, f->cmds + insert, sizeof(GxCmd) * ntail);
    f->ncmds = (uint32_t)insert;
    mode_emit(f, order, m);
    f->cmds = grow(f->cmds, &f->cap_cmds, f->ncmds + ntail, sizeof(GxCmd));
    memcpy(f->cmds + f->ncmds, tail, sizeof(GxCmd) * ntail);
    f->ncmds += ntail;
    free(tail);
}
/* Party Race's dark mode (gx.frag, GX_XR_GRADE 1) is for the menus' own frames and backgrounds: pictures (the tracks, faces, previews; maintainer, 2027-01-01:
 * "the pictures of the tracks shouldn't be affected") and models are drawn as they are. A flat quad is a picture when the part of its texture it shows
 * has enough strong colours that are not blue (the menus' own pieces are blue, grey and white) or is busy all over; everything that is no quad is a model. Those draws get a
 * copy of their state without the grade. */
static int party_picture(const GxFrame* f, const GxCmd* c) {
    static struct { int tex; uint32_t gen; float u0, v0, u1, v1; int is; } memo[256];
    if (c->tex[0] < 0) return 0;                            /* no texture: a plain piece of the menu */
    GxTexture* t = gx_texture_get(c->tex[0]);
    if (!t || t->is_copy) return 1;                         /* what was drawn into a texture: a racer on a card, a preview */
    if (!t->rgba || t->bc7_levels || !t->width || !t->height) return 0;
    float u0, v0, u1, v1;
    vote_uv(f, c, &u0, &v0, &u1, &v1);
    const unsigned h = ((unsigned)t->id * 2654435761u ^ (unsigned)(int)(u0 * 977.0f) * 40503u ^ (unsigned)(int)(v0 * 991.0f) * 69069u ^ (unsigned)(int)(u1 * 983.0f) * 7919u) >> 24;
    if (memo[h].tex == t->id + 1 && memo[h].gen == t->gen && memo[h].u0 == u0 && memo[h].v0 == v0 && memo[h].u1 == u1 && memo[h].v1 == v1) return memo[h].is;
    int seen = 0, strong = 0, busy = 0, pairs = 0, last[3] = {0, 0, 0}, had = 0;
    for (int y = 0; y < 14; y++) for (int x = 0; x < 14; x++) {
        float u = u0 + (u1 - u0) * ((float)x + 0.5f) / 14.0f, v = v0 + (v1 - v0) * ((float)y + 0.5f) / 14.0f;
        u -= floorf(u); v -= floorf(v);
        const uint8_t* q = t->rgba + 4u * ((uint32_t)(v * (float)t->height) % t->height * t->width + (uint32_t)(u * (float)t->width) % t->width);
        if (q[3] < 64) { had = 0; continue; }
        if (had && x) { pairs++; busy += abs(q[0] - last[0]) + abs(q[1] - last[1]) + abs(q[2] - last[2]); }   /* how much it changes from point to point */
        had = 1; last[0] = q[0]; last[1] = q[1]; last[2] = q[2];
        const int hi = q[0] > q[1] ? (q[0] > q[2] ? q[0] : q[2]) : (q[1] > q[2] ? q[1] : q[2]), lo = q[0] < q[1] ? (q[0] < q[2] ? q[0] : q[2]) : (q[1] < q[2] ? q[1] : q[2]);
        seen++;
        if ((hi > 40 && (hi - lo) * 100 > hi * 30 && q[2] + 16 < (q[0] > q[1] ? q[0] : q[1])) || (hi > 110 && (hi - lo) * 100 > hi * 72)) strong++;   /* or a bright, deep blue (Sonic): the menus' blues are pale */
    }
    memo[h].tex = t->id + 1; memo[h].gen = t->gen; memo[h].u0 = u0; memo[h].v0 = v0; memo[h].u1 = u1; memo[h].v1 = v1;
    /* strong colours other than blue, or a busy picture that fills its place (a track at night is all blue) */
    return memo[h].is = seen > 8 && (strong * 100 >= seen * 12 || (seen >= 120 && pairs > 80 && busy / pairs >= 42));
}
static void party_theme_frame(GxFrame* f) {
    int any = 0;
    for (uint32_t i = 0; i < f->nunis && !any; i++) any = f->unis[i].xfr[GX_XR_GRADE] == 1u;
    if (!any) return;
    GxCmd* out = malloc(sizeof(GxCmd) * ((size_t)f->ncmds * 2u + 4u));
    if (!out) return;
    struct { uint32_t from, to; } map[96]; unsigned nmap = 0;
    uint32_t n = 0; int cur = -1, plain = 0;
    for (uint32_t i = 0; i < f->ncmds; i++) {
        const GxCmd c = f->cmds[i];
        if (c.type == GXC_STATE) { cur = (int)i; plain = 0; out[n++] = c; continue; }
        if (c.type == GXC_DRAW && c.b && cur >= 0 && f->unis[f->cmds[cur].a].xfr[GX_XR_GRADE] == 1u && f->unis[f->cmds[cur].a].xfr[0x26] != 0) {
            const int want = c.b != 6 || party_picture(f, &c);
            if (want != plain) {
                GxCmd s = f->cmds[cur];
                if (want) {
                    unsigned k = 0;
                    while (k < nmap && map[k].from != s.a) k++;
                    if (k == nmap) {
                        if (nmap == 96) { out[n++] = c; continue; }
                        f->unis = grow(f->unis, &f->cap_unis, f->nunis + 1, sizeof(GxUniforms));
                        f->unis[f->nunis] = f->unis[s.a];
                        f->unis[f->nunis].xfr[GX_XR_GRADE] = 0;
                        map[nmap].from = s.a; map[nmap++].to = f->nunis++;
                    }
                    s.a = map[k].to;
                }
                out[n++] = s; plain = want;
            }
        }
        out[n++] = c;
    }
    f->cmds = grow(f->cmds, &f->cap_cmds, n, sizeof(GxCmd));
    memcpy(f->cmds, out, sizeof(GxCmd) * n);
    f->ncmds = n;
    free(out);
}
