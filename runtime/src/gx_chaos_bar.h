/* Running Gear Shadow's Chaos bar and the flash of his Chaos Control (chaos_shadow.c), part of gx_render.c. Drawn like the
 * other prompts through the HUD's own pieces, in the player's own view; laid out for a one-player screen (640 x 480). */
float chaos_bar(unsigned seat);
float chaos_flash(unsigned seat);
int chaos_move(unsigned seat);

static int chaos_white(void) {
    static int tex = -1, tried;
    if (tried) return tex;
    tried = 1;
    uint8_t* px = malloc(4 * 4 * 4);
    if (!px) return -1;
    memset(px, 255, 4 * 4 * 4);
    tex = gx_texture_from_rgba(4, 4, px);
    if (tex < 0) free(px);
    return tex;
}
/* a picture of the ability (chaos/<name>.png): `cells` pictures side by side, number `cell`; -1 = none */
static int chaos_picture(const char* path, int* texs, int* tried, int cells, int cell) {
    if (!*tried) {
        *tried = 1;
        for (int i = 0; i < cells; i++) texs[i] = -1;
        int w = 0, h = 0, comp = 0;
        unsigned char* file = stbi_load(path, &w, &h, &comp, 4);
        const int cw = w / cells;
        for (int i = 0; file && i < cells; i++) {
            uint8_t* px = malloc((size_t)cw * h * 4);
            if (!px) break;
            for (int y = 0; y < h; y++) memcpy(px + 4 * cw * (h - 1 - y), file + 4 * (w * y + cw * i), 4 * (size_t)cw);  /* bottom to top */
            texs[i] = gx_texture_from_rgba((uint32_t)cw, (uint32_t)h, px);
            if (texs[i] < 0) free(px);
        }
        stbi_image_free(file);
    }
    return texs[cell];
}
static void chaos_image(GxFrame* f, const VoteBase* B, int tex, float x0, float y0, float x1, float y1, const float rgba[4]) {
    float bl[2], br[2], tl[2], tr[2];
    if (tex < 0) return;
    gauge_pt(bl, x0, y1); gauge_pt(br, x1, y1); gauge_pt(tl, x0, y0); gauge_pt(tr, x1, y0);
    g_gauge_tex = tex;
    gauge_quad(f, B, bl, br, tl, tr, rgba);
}
/* a leaning piece: from x0 to x1 at the bottom, as the boost bar below it leans */
static void chaos_piece(GxFrame* f, const VoteBase* B, float x0, float x1, float yt, float yb, const float rgba[4]) {
    const float lean = 0.75f * (yb - yt);
    float bl[2], br[2], tl[2], tr[2];
    gauge_pt(bl, x0, yb); gauge_pt(br, x1, yb);
    gauge_pt(tl, x0 + lean, yt); gauge_pt(tr, x1 + lean, yt);
    gauge_quad(f, B, bl, br, tl, tr, rgba);
}
static void chaos_bar_draw(GxFrame* f, VoteBase base, int insert, float bar, float flash, int move) {
    static const char* k_card[7] = {"chaos/hud-control.png", "chaos/hud-spear.png", "chaos/hud-blast.png", NULL, NULL, NULL, NULL};
    static char own_card[4][600], own_name[4][600];
    const int spear = move == 1, blast = move == 2, axel = move == 5, dash = move == 4, psy = move == 3 || dash;
    const int missiles = move == 6;
    if (missiles && !k_card[move]) {                       /* Tails' Cyclone */
        const char* registry_gear_ability_file(const char* file, char* out, size_t n);
        k_card[move] = registry_gear_ability_file("hud.png", own_card[3], sizeof own_card[0]);
        registry_gear_ability_file("name.png", own_name[3], sizeof own_name[0]);
    }
    if (axel && !k_card[move]) {  /* Blaze's */
        const char* registry_tornado_file(const char* file, char* out, size_t n);
        k_card[move] = registry_tornado_file("hud.png", own_card[2], sizeof own_card[0]);
        registry_tornado_file("name.png", own_name[2], sizeof own_name[0]);
    }
    if (psy && !k_card[move]) {  /* Silver's, from his own folder */
        const char* registry_smash_file(const char* file, char* out, size_t n);
        k_card[move] = registry_smash_file(dash ? "dash-hud.png" : "hud.png", own_card[dash], sizeof own_card[0]);
        registry_smash_file(dash ? "dash-name.png" : "name.png", own_name[dash], sizeof own_name[0]);
    }
    const int tex = chaos_white();
    if (tex < 0 || base.cmd < 0) return;
    g_mode_nlater = 0;
    g_gauge_tex = tex;
    if (flash != 0.0f) {  /* Chaos Control's green-white light, Chaos Blast's red one */
        const float red = -flash, light[4] = {flash > 0 ? 0.55f + 0.45f * flash : 1.0f, flash > 0 ? 1.0f : 0.12f + 0.45f * red, flash > 0 ? 0.78f + 0.2f * flash : 0.05f + 0.25f * red,
                                              (flash > 0 ? 0.62f : 0.55f) * flash * flash};
        /* his own view only: it covered the other players' pictures too (split screen, 2026-12-30) */
        const float left = g_gauge_views > 2 && g_gauge_vx > 0.0f ? 0.0f : -3.0f, right = g_gauge_views > 2 && g_gauge_vx < 0.0f ? 0.0f : 3.0f;
        const float low = g_gauge_views > 1 && g_gauge_vy > -0.5f ? 0.0f : -3.0f, high = g_gauge_views > 1 && g_gauge_vy < -0.5f ? 0.0f : 3.0f;
        const float bl[2] = {left, low}, br[2] = {right, low}, tl[2] = {left, high}, tr[2] = {right, high};
        gauge_quad(f, &base, bl, br, tl, tr, light);
    }
    if (bar >= 0.0f) {
        /* the emerald, the move's name over a thin green line and the red bar, how full it is in percent */
        static int name[7], digits[11], card[7], tried[15];
        const int full = bar >= (spear || missiles ? 0.5f : dash ? 0.333f : psy ? 0.35f : 1.0f);  /* enough for this one */
        const float x0 = 394.0f, x1 = 512.0f, y0 = 403.5f, y1 = 411.0f, fill = x0 + bar * (x1 - x0);
        const float beat = full ? 0.5f + 0.5f * sinf((float)(race_clock_ns() / 1000000ull % 700ull) * (6.2831853f / 700.0f)) : 0.0f;
        const float slot[4] = {0.03f, 0.02f, 0.03f, 0.82f}, red[4] = {0.95f, 0.13f + 0.25f * beat, 0.08f + 0.15f * beat, 1.0f};
        /* Chaos Control green, Chaos Spear yellow, Chaos Blast red */
        float green[4] = {(spear ? 1.0f : 0.25f + 0.5f * beat), spear ? 0.90f + 0.1f * beat : 1.0f, (spear ? 0.12f : 0.72f) + 0.2f * beat, full ? 1.0f : 0.55f};
        float words[4] = {spear ? 1.0f : 0.35f + 0.5f * beat, spear ? 0.92f + 0.08f * beat : 1.0f, (spear ? 0.25f : 0.78f) + 0.2f * beat, full ? 1.0f : 0.80f}, dark[4] = {0.0f, 0.0f, 0.0f, 0.65f};
        if (missiles) { green[0] = words[0] = 1.0f; green[1] = words[1] = 0.80f + 0.18f * beat; green[2] = words[2] = 0.10f + 0.35f * beat; }
        if (axel) { green[0] = words[0] = 1.0f; green[1] = words[1] = 0.52f + 0.30f * beat; green[2] = words[2] = 0.10f + 0.25f * beat; }
        if (blast) { green[0] = words[0] = 1.0f; green[1] = words[1] = 0.32f + 0.35f * beat; green[2] = words[2] = 0.22f + 0.35f * beat; }
        if (psy) { green[0] = words[0] = 0.20f + 0.45f * beat; green[1] = words[1] = 1.0f; green[2] = words[2] = 0.95f; }
        const float teal[4] = {0.10f + 0.20f * beat, 0.80f + 0.2f * beat, 0.78f + 0.2f * beat, 1.0f};
        chaos_piece(f, &base, x0 - 3.0f, x1 + 2.5f, y0 - 4.6f, y1 + 1.6f, slot);
        chaos_piece(f, &base, x0 + 6.6f, x1 + 6.6f, y0 - 3.0f, y0 - 1.3f, green);
        if (bar > 0.004f) chaos_piece(f, &base, x0, fill, y0, y1, psy ? teal : red);
        for (int k = 1; k <= (dash ? 2 : psy); k++) { const float at = x0 + (dash ? 0.333f * (float)k : 0.35f) * (x1 - x0); chaos_piece(f, &base, at - 0.7f, at + 0.7f, y0, y1, slot); }  /* what one dash, the least a smash takes */
        if (spear || missiles) chaos_piece(f, &base, 0.5f * (x0 + x1) - 0.7f, 0.5f * (x0 + x1) + 0.7f, y0, y1, slot);  /* what one spear, or two missiles, take */
        const int word = missiles ? chaos_picture(own_name[3], name + 6, &tried[13], 1, 0) : axel ? chaos_picture(own_name[2], name + 5, &tried[11], 1, 0) : psy ? chaos_picture(own_name[dash], name + move, &tried[dash ? 9 : 7], 1, 0) : blast ? chaos_picture("chaos/name-blast.png", name + 2, &tried[2], 1, 0) : spear ? chaos_picture("chaos/name-spear.png", name + 1, &tried[3], 1, 0) : chaos_picture("chaos/name.png", name, &tried[0], 1, 0);
        for (int k = 0; k < 2; k++) {  /* a shadow, then the word: 256 x 32 at 13 high */
            const float o = k ? 0.0f : 1.1f, wx = x0 + 6.0f + o, wy = y0 - 18.5f + o;
            chaos_image(f, &base, word, wx, wy, wx + (missiles ? 90.0f : 104.0f), wy + 13.0f, k ? words : dark);  /* a long name: clear of "100%" */
        }
        const int percent = (int)(bar * 100.0f + 0.001f), sign[4] = {percent / 100, percent / 10 % 10, percent % 10, 10};
        for (int k = 0; k < 8; k++) {
            const int c = sign[k & 3];
            if ((k & 3) == 0 && percent < 100) continue;
            if ((k & 3) == 1 && percent < 10) continue;
            const float o = k < 4 ? 1.1f : 0.0f, dx = x1 - 23.0f + 7.6f * (float)(k & 3) + o, dy = y0 - 17.5f + o;
            chaos_image(f, &base, chaos_picture("chaos/digits.png", digits, &tried[1], 11, c), dx, dy, dx + 9.0f, dy + 12.0f, k < 4 ? dark : words);
        }
        const float lit = full ? 1.0f : 0.45f, gem[4] = {lit, lit, lit, 1.0f}, r = 19.0f + 1.8f * beat, cx = x0 - 9.0f, cy = y0 - 2.5f;
        chaos_image(f, &base, chaos_picture(k_card[move], card + move, &tried[missiles ? 14 : axel ? 12 : dash ? 10 : move == 3 ? 8 : 4 + move], 1, 0), cx - r, cy - r, cx + r, cy + r, gem);
    }
    g_gauge_tex = -1;
    gauge_insert(f, insert);
}
