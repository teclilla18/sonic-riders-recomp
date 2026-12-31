/* Only the game thread touches the sockets. Publish complete visible pages
 * for GX, which can consume their FIFO tags a few frames later. */
enum LiveAction {
    L_NONE, L_EXIT, L_JOIN, L_HOST, L_ENTER, L_ADD, L_DONE, L_READY,
    L_START, L_ALLOW, L_DENY, L_NEXT, L_PREV
};
typedef struct {
    char label[32];
    int action, seat;
    uint32_t id;
    char address[48];
} LiveRow;
static struct {
    int hint, active, opened, sent, cursor, first, count, page, editing, failed;
    uint64_t refresh;
    char input[LAN_ADDRESS];
    const LanLobby* room;
    LiveRow rows[64];
} live;
static OnlineRows published[8];
static atomic_flag page_lock = ATOMIC_FLAG_INIT;
static unsigned generation;

void online_read_rows(unsigned id, OnlineRows* out) {
    while (atomic_flag_test_and_set(&page_lock)) {}
    *out = published[id % 8];
    atomic_flag_clear(&page_lock);
}
static unsigned live_publish(void) {
    OnlineRows view = {0};
    if (live.cursor < live.first) live.first = live.cursor;
    if (live.cursor >= live.first + 5) live.first = live.cursor - 4;  /* five rows under the tab */
    view.selected = live.cursor - live.first;
    while (view.count < 5 && live.first + view.count < live.count) {
        int i = view.count++;
        LiveRow* row = &live.rows[live.first + i];
        memcpy(view.text[i], row->label, sizeof row->label);
        view.seat[i] = row->seat;
    }
    while (atomic_flag_test_and_set(&page_lock)) {}
    if (memcmp(&view, &published[generation], sizeof view)) {
        generation = (generation + 1) % 8;
        published[generation] = view;
    }
    atomic_flag_clear(&page_lock);
    return ONLINE_PAGE | ONLINE_LIVE | (generation << 16);
}

static LiveRow* live_row(int action, const char* label) {
    LiveRow* row = &live.rows[live.count++];
    *row = (LiveRow){.action = action};
    snprintf(row->label, sizeof row->label, "%s", label);
    return row;
}
enum { EDIT_NAME = 1, EDIT_CODE, EDIT_IP, EDIT_DIRECT };
static size_t live_input_max(int kind) {
    return kind == EDIT_CODE ? 10 : kind == EDIT_IP ? LAN_ADDRESS - 1 : LAN_NAME - 1;
}
static void live_rows(void) {
    const LanLobby* v = live.room;
    const RelayInfo* r = relay_info();
    int server = live.opened && lan_lobby_relay();
    live.count = 0;
    int hint = 2 + online_choice;
    if (live.failed || (v && v->error[0]) || (server && r->error[0])) {
        live_row(L_EXIT, "Connect Error");
        live_row(L_EXIT, "Back");
        hint = 21;
    } else if (live.editing) {
        const char* keys = live.editing == EDIT_NAME ? "abcdefghijklmnopqrstuvwxyz0123456789" :
                           live.editing == EDIT_IP ? "0123456789.:abcdefghijklmnopqrstuvwxyz-" : "0123456789";
        size_t len = strlen(live.input);
        char tail[24];  /* a long address: its end, where the typing happens */
        snprintf(tail, sizeof tail, "..%s", live.input + (len > 18 ? len - 18 : 0));
        live_row(L_DONE, live.input[0] ? live.editing == EDIT_IP && len > 20 ? tail : live.input : live.editing == EDIT_NAME ? "Player Name" : "Enter");
        for (; *keys; ++keys) live_row(L_ADD, (char[]){*keys, 0});
        live_row(L_DONE, "Done");
        hint = 19;
    } else if (v && v->state != LAN_IDLE) {
        int host = v->state == LAN_HOSTING;
        int seats = server ? r->seats : host ? lan_room_limit() : v->players;
        int ready = v->players > 1 && (!server || v->players == r->count);
        if (server) for (int i = 1; i < seats; i++)
            if (r->used[i] && !r->ready[i]) ready = 0;
        if (v->state == LAN_STARTING) live_row(L_NONE, "Starting");
        else if (v->state == LAN_JOINING) live_row(L_NONE, "Connecting");
        else if (host && v->pending) {
            live_row(L_ALLOW, "Accept");
            live_row(L_NONE, v->pending_name);
            live_row(L_DENY, "Decline");
        } else if (host) live_row(ready ? L_START : L_NONE, ready ? "Start Race" : "Finding Players");
        else if (server) live_row(L_READY, r->ready[r->seat] ? "Ready" : "Get Ready");
        else live_row(L_NONE, "Connected");
        if (v->my_code[0]) live_row(L_NONE, v->my_code);
        else if (host && !server && online_choice == ONLINE_LOCAL && v->my_ip[0]) {  /* what others type in Enter Address */
            char line[32];
            snprintf(line, sizeof line, "%s%s", strlen(v->my_ip) > 12 ? "" : "Address ", v->my_ip);
            live_row(L_NONE, line);
        }
        for (int i = 0; i < seats && i < LAN_MAX_PLAYERS; ++i) {
            int used = server ? r->used[i] : i < v->players;
            const char* name = server ? r->names[i] : v->names[i];
            if (!used) continue;  /* the room grows as players come: no list of empty seats */
            LiveRow* row = live_row(L_NONE, "");
            row->seat = i + 1;
            snprintf(row->label, sizeof row->label, "%d %s%.14s", i + 1,
                     !i ? "Host " : used && server && r->ready[i] ? "Ready " : "", used ? name : "Open");
        }
        hint = 20;
    } else if (online_choice == ONLINE_LOCAL) {
        live_row(L_HOST, "Host Race");
        live_row(L_ENTER, "Enter Address");
        for (int i = 0; v && i < v->count; i++) {
            const LanFound* f = &v->found[i];
            if (f->open && f->compatible) {
                LiveRow* row = live_row(L_JOIN, f->name);
                snprintf(row->address, sizeof row->address, "%s", f->ip);
            }
        }
    } else if (online_choice == ONLINE_DIRECT) {
        live_row(L_HOST, "Host Race");
        live_row(L_ENTER, "Enter Code");
    } else if (!server || r->state != RELAY_ONLINE) live_row(L_NONE, "Connecting");
    else if (online_choice == ONLINE_BROWSE) {
        if (!r->rooms_n) live_row(L_NONE, "No Rooms");
        for (int i = 0; i < r->rooms_n; i++) {
            int open = r->rooms[i].same && !r->rooms[i].racing && r->rooms[i].players < r->rooms[i].seats;
            LiveRow* row = live_row(open ? L_JOIN : L_NONE, "");
            row->id = r->rooms[i].id;
            /* why a room cannot be joined stands beside it: a grey row alone was taken for a wrong version (players, 2026-12-27) */
            if (!r->rooms[i].same || r->rooms[i].racing)  /* short: a row holds about 18 letters */
                snprintf(row->label, sizeof row->label, "%.10s %s", r->rooms[i].host, r->rooms[i].same ? "Racing" : "Version");
            else snprintf(row->label, sizeof row->label, "%.12s %d/%d", r->rooms[i].host, r->rooms[i].players, r->rooms[i].seats);
        }
        if (live.page) live_row(L_PREV, "Previous");
        if ((live.page + 1) * 8 < r->rooms_total) live_row(L_NEXT, "Next");
    } else live_row(L_NONE, online_choice == ONLINE_QUICK ? "Searching" : "Connecting");
    if (!live.editing && live.rows[0].action != L_EXIT) live_row(L_EXIT, "Leave");
    if (live.cursor >= live.count) live.cursor = 0;
    if (live.count <= 6) live.first = 0;
    else if (live.first > live.count - 6) live.first = live.count - 6;
    if (hint != live.hint) menu_online_help(hint);
    live.hint = hint;
}
static void live_exit(void) {
    if (live.opened) {
        lan_lobby_leave();
        lan_lobby_close();
    }
    lan_native_session(0);
    memset(&live, 0, sizeof live);
    online_hint();
    rt_log("[online] closed native service");
}
/* A failed join still owns the Mode Select task. Drop every submenu before
 * releasing the lobby so Back and Confirm work immediately on the Online row. */
/* The original Switch races in rooms of up to four players for now (user decision, 2026-12-18). Its processor cannot
 * hold an eight-racer online race at full speed (45-52 fps on the OLED at CPU 1785, game thread busy all the time, GPU
 * not the limit), and a device that is behind either slows the room or is dropped. Rooms it hosts hold four; a room
 * that grows past four while it is a guest is left with a message. SR_TEST_SMALLROOM=1: the same on a PC (tests). */
static int small_console(void) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    return 1;
#else
    static int t = -1;
    if (t < 0) t = getenv("SR_TEST_SMALLROOM") != NULL;
    return t;
#endif
}
static void live_too_big(void) {
    press_frame = 0;
    online_choices = online_capacity = online_options = 0;
    live_exit();
    mode_select_online(1);
    online_loading_set(0);
    overlay_set_banner("This console races in rooms of up to four players for now.\nThe room has more than four, so you were moved out.");
    rt_log("[online] room of more than four players on a console limited to four: left, back at Mode Select");
}
/* why: the server's or lobby's own words (e.g. "Nobody else is searching right now. Try again, or create a room."),
 * shown as they are: every reason used to read "Connection lost" (Discord 2026-12-19: Quick Race seemed to quit
 * for no reason) */
static void live_connection_lost_why(const char* reason) {
    char why[200];  /* a copy: live_exit clears the lobby's text, and the reason read "Connection lost" again */
    snprintf(why, sizeof why, "%s", reason ? reason : "");
    press_frame = 0;
    online_choices = online_capacity = online_options = 0;
    live_exit();
    mode_select_online(1);
    online_loading_set(0);
    if (why[0]) {
        char b[256];
        snprintf(b, sizeof b, "%s\nChoose Online to try again.", why);
        overlay_set_banner(b);
    } else overlay_set_banner("Connection lost. Choose Online to try again.");
    rt_log("[online] %s, back at Mode Select", why[0] ? why : "connection lost");
}
static void live_connection_lost(void) { live_connection_lost_why(NULL); }
static void live_open(void) {
    live.active = 1;
    live.cursor = live.first = 0;
    if (!g_settings.online_name[0] || online_choice == ONLINE_OPTIONS) {
        live.editing = EDIT_NAME;
        snprintf(live.input, sizeof live.input, "%s", g_settings.online_name);
    } else if (online_choice == ONLINE_CODE && !live.input[0]) live.editing = EDIT_CODE;
    else {
        live.opened = 1;
        lan_native_session(1);
        int discovery = lan_lobby_open();
        if (online_choice == ONLINE_LOCAL) live.failed = !discovery;
        else if (online_choice != ONLINE_DIRECT)
            live.failed = !lan_lobby_relay_open(g_settings.online_name);
        live.room = lan_lobby_poll();
    }
    live_rows();
}
static void live_accept(int back) {
    size_t n = strlen(live.input);
    if (back) {
        if (live.editing && n) live.input[n-1] = 0;
        else if (live.editing && live.opened) live.editing = live.cursor = 0;
        else { live_exit(); return; }
    } else {
        LiveRow* row = &live.rows[live.cursor];
        const char* name = g_settings.online_name;
        switch (row->action) {
        case L_EXIT: live_exit(); return;
        case L_HOST:
            if (online_choice == ONLINE_LOCAL) lan_lobby_host(name);
            else lan_lobby_host_inet(name);
            live.cursor = 0;
            break;
        case L_ENTER:
            live.editing = online_choice == ONLINE_LOCAL ? EDIT_IP : EDIT_DIRECT;
            live.input[0] = 0;
            live.cursor = 0;
            break;
        case L_ADD:
            if (n < live_input_max(live.editing)) {
                live.input[n] = row->label[0];
                live.input[n+1] = 0;
            }
            break;
        case L_DONE:
            if (!n) break;
            if (live.editing == EDIT_NAME) {
                lan_clean_name(g_settings.online_name, live.input);
                settings_apply();
                live.input[0] = 0;
                if (online_choice == ONLINE_OPTIONS) { live_exit(); return; }
            } else if (live.editing == EDIT_CODE && n != 10) break;
            else if (live.editing == EDIT_IP) lan_lobby_join(live.input, name);
            else if (live.editing == EDIT_DIRECT) lan_lobby_join_inet(live.input, name);
            live.editing = live.cursor = 0;
            if (!live.opened) { live_open(); return; }
            break;
        case L_JOIN:
            if (online_choice == ONLINE_LOCAL) lan_lobby_join(row->address, name);
            else lan_lobby_relay_join_room(row->id);
            live.cursor = 0;
            break;
        case L_READY: relay_set_ready(!relay_info()->ready[relay_info()->seat]); break;
        case L_START: lan_lobby_start(); break;
        case L_ALLOW: case L_DENY: lan_lobby_answer(row->action == L_ALLOW); break;
        case L_NEXT: case L_PREV:
            live.page += row->action == L_NEXT ? 1 : -1;
            live.cursor = live.refresh = 0;
            break;
        }
    }
    live_rows();
}

/* The guest OS's timers (OSAlarm) over the session start's time jump (cpu.c ppc_detclock_session): a timer keeps the
 * time it had left, a repeating one starts a fresh period, and the decrementer is set for the first of them on game
 * time, the same on every machine. OSAlarm: +0x08 fire (s64), +0x10 prev, +0x14 next, +0x18 period (s64), +0x20 start
 * (s64); the queue's head and tail at 8021BC70; the system time offset at 800030D8. */
static void timers_align(uint64_t before) {
    enum { QUEUE = 0x8021BC70u, SYSOFF = 0x800030D8u, MAX = 48 };
    uint64_t ppc_detclock_base(void);
    void sched_set_decrementer(uint32_t v);
    int64_t off = (int64_t)ld64(SYSOFF), old_now = (int64_t)before + off, now = (int64_t)ppc_detclock_base() + off;
    uint32_t a[MAX]; int64_t fire[MAX]; int n = 0, periodic = 0;
    for (uint32_t q = ld32(QUEUE); q >= 0x80000000u && q < 0x81800000u && n < MAX; q = ld32(q + 0x14)) {
        int64_t period = (int64_t)ld64(q + 0x18), left = (int64_t)ld64(q + 0x08) - old_now;
        if (period > 0) { st64(q + 0x20, (uint64_t)now); fire[n] = now + period; periodic++; }
        else fire[n] = now + (left > 0 ? left : 0);
        st64(q + 0x08, (uint64_t)fire[n]);
        a[n++] = q;
    }
    for (int i = 1; i < n; i++)  /* the queue is kept in firing order */
        for (int j = i; j > 0 && fire[j] < fire[j - 1]; j--) {
            int64_t f = fire[j]; fire[j] = fire[j - 1]; fire[j - 1] = f;
            uint32_t t = a[j]; a[j] = a[j - 1]; a[j - 1] = t;
        }
    for (int i = 0; i < n; i++) { st32(a[i] + 0x10, i ? a[i - 1] : 0); st32(a[i] + 0x14, i + 1 < n ? a[i + 1] : 0); }
    if (n) {
        st32(QUEUE, a[0]); st32(QUEUE + 4, a[n - 1]);
        int64_t d = fire[0] - now;
        sched_set_decrementer((uint32_t)(d < 0 ? 0 : d > 0x7FFFFFFF ? 0x7FFFFFFF : d));
    }
    rt_log("[online] session clock: game time moved on, %d timers carried over (%d repeating)", n, periodic);
}

/* The device's keyboard for the text rows (menu.cpp overlay_native_edit): open while a field is edited; what was
 * typed goes into the field, Enter / the console keyboard's OK is Done, Esc cancels. */
void overlay_native_edit(int kind, const char* initial);
int overlay_native_edit_take(char* out, int cap);
static void live_keyboard(void) {
    static int shown;
    int kind = live.active ? live.editing : 0;
    if (kind != shown) { overlay_native_edit(kind, live.input); shown = kind; }
    if (!kind) return;
    char typed[128];
    int n = overlay_native_edit_take(typed, (int)sizeof typed);
    const char* allowed = kind == EDIT_NAME ? "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789" : kind == EDIT_IP ? "0123456789.:abcdefghijklmnopqrstuvwxyz-" : "0123456789";
    size_t max = live_input_max(kind);
    for (int i = 0; i < n && live.editing == kind; i++) {
        char c = typed[i];
        size_t len = strlen(live.input);
        if (c == '\r') { live.input[0] = 0; continue; }           /* the whole text follows */
        if (c == 0x1B) { live.input[0] = 0; live_accept(1); break; }  /* cancelled */
        if (c == '\b') { if (len) live.input[len - 1] = 0; continue; }  /* deletes; on an empty field it does nothing (it used to leave the field: user, 2026-12-18). Esc / B go back */
        if (c == '\n') { live.cursor = 0; live_accept(0); break; }   /* row 0 is the field itself: Done */
        if (kind != EDIT_NAME && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');  /* names keep their capitals (user, 2026-12-18) */
        if (strchr(allowed, c) && c && len < max) { live.input[len] = c; live.input[len + 1] = 0; }
    }
    if (n) live_rows();
}

static void live_poll(void) {
    static int covered;  /* frames shown behind the black loading screen before the machines connect */
    live_keyboard();
    if (!live.active) { covered = 0; return; }
    if (menu_screen(NULL) != 0x0F) {
        if (covered) online_loading_set(0);
        covered = 0;
        live_exit();
        online_choices = online_options = 0;
        mode_select_online(0);
        return;
    }
    if (live.failed) { live_connection_lost(); return; }
    if (!live.opened) return;
    const LanLobby* v = live.room = lan_lobby_poll();
    if (v->error[0] || (lan_lobby_relay() && relay_info()->error[0])) {
        live_connection_lost_why(v->error[0] ? v->error : relay_info()->error);
        return;
    }
    if (small_console() && (lan_lobby_relay() ? relay_info()->in_room && relay_info()->count > 4 : v->players > 4)) {
        live_too_big();
        return;
    }
    if (lan_lobby_relay() && relay_info()->state == RELAY_ONLINE && v->state == LAN_IDLE) {
        if (!live.sent) {
            live.sent = 1;
            switch (online_choice) {
            case ONLINE_QUICK: lan_lobby_relay_quick(1); break;
            case ONLINE_CODE: lan_lobby_relay_join(live.input); break;
            case ONLINE_CREATE: case ONLINE_PRIVATE:
                lan_lobby_relay_create(online_choice == ONLINE_CREATE); break;
            }
        }
        /* Quick Race: the server looks for a room only when asked, so a room opened a moment later was never
         * found and the player sat on "Searching" until the server gave up. Ask again every few seconds. */
        if (online_choice == ONLINE_QUICK && live.sent && !relay_info()->in_room && platform_now_ns() >= live.refresh) {
            if (live.refresh) lan_lobby_relay_quick(1);
            live.refresh = platform_now_ns() + 4000000000ull;
        }
        if (online_choice == ONLINE_BROWSE && platform_now_ns() >= live.refresh) {
            lan_lobby_relay_list(live.page);
            live.refresh = platform_now_ns() + 3000000000ull;
        }
    }
    if (!v->ready) {
        if (covered) { covered = 0; online_loading_set(0); }  /* called off again */
        live_rows();
        return;
    }
    /* The black "Loading online multiplayer" screen first, a few frames ahead: net_connect() and the wait for the
     * other machines' first inputs stand still on the last picture. That was the game's own Mode Select without its
     * Online row, frozen for a second or two (user picture, 2026-12-23). It goes once the first inputs
     * are through (netplay.c). */
    if (covered < 4) { if (!covered++) online_loading_set(1); return; }
    covered = 0;

    /* The same Normal Race row is still active on every machine. Do not
     * reload the executable, reinitialise GX or touch the offline card. */
    const char* spec = v->inet ? (v->me ? "inet:join" : "inet:host") :
                                (v->me ? "lan:join" : "lan:host");
    lan_lobby_handoff();
    lan_lobby_close();
    live.opened = 0;
    memset(g_peers, 0, sizeof g_peers);
    g_native_session = 1;
    g_online_cpus = !!g_settings.online_cpus;
    g_online_ring_caps = !!g_settings.online_ring_capsules;
    g_online_fair_caps = !!g_settings.fair_capsules;
    native_save_keep();
    /* The host fixes its own rules BEFORE it connects: net_connect() sends them to the guests (WELCOME), and an
     * unfixed rule can read differently at that moment than the value fixed afterwards. Super Sonic flight did: with
     * the fixed clock already on (Time Attack uploads) settings_super_flight() says off until it is fixed, so the
     * host sent "off" and then raced with "on" (user's PC host + OLED guest, 2026-12-17: desync at the stage load,
     * frames 9599 and 1579). */
    if (!v->me) {
        settings_fix_ring_cap(settings_ring_cap());
        settings_fix_boost_hold(settings_boost_hold());
        settings_fix_turb_button(settings_turb_button());
        settings_fix_ring_replenish(settings_ring_replenish());
        settings_fix_super_flight(settings_super_flight_setting());
        settings_fix_super_classic(settings_super_classic_setting());
        settings_fix_super_opts(settings_super_opts_setting());
    }
    if (!net_connect(spec)) {
        native_save_restore();
        if (relay_active()) relay_end();
        g_native_session = g_inet = 0;
        live_connection_lost();
        return;
    }
    if (g_rec) { fclose(g_rec); g_rec = NULL; }
    void exi_online_card(void);
    exi_online_card();
    g_frame = 0;
    g_gate_jobs = 0;
    g_gate_open = 1;  /* nothing is loading as the session starts */
    /* The racer records keep the last race until the next one loads. A machine that had raced since it was started
     * (offline, or an earlier room) entered the session with them and a freshly started one with zeros: the first
     * checksum differed (PC host just started + OLED guest after a race, 2026-12-17: DESYNC at frame 1). Every machine
     * starts a session from the freshly-started state. */
    if (!getenv("SR_TEST_STALE"))  /* tests: the old behaviour */
    memset(mem_phys(GAME_PLAYERS), 0, 8u * 0x1080u);
    /* The race phase word (0x10 before a race) is another leftover: a machine whose title screen never ran its
     * first race set-up (seen with custom music on the title: its own song changes how the title runs) still had 0
     * there, every other machine 0x10, and the first checksum differed (DESYNC at frame 1, every try, 2026-12-21:
     * Discord "a player with custom music joined and we couldn't play"). Every machine starts with 0x10. */
    if (!getenv("SR_TEST_STALE"))
    st32(GAME_RACE_PHASE, 0x10u);
    /* The racer count (8021B8C0) and the human count are two more leftovers the session's checksum covers: a freshly
     * started game has 1 and 1 at Mode Select, a machine whose last race ended in the middle (a room that broke up)
     * still had that race's 8 racers, or 8 and no humans. Every room it joined after that ended at once with
     * "DESYNC at frame 1" against it, for everybody, until that player restarted the game (testers' five-player
     * rooms, 2026-12-25: the two checksums in their logs are exactly those values). Every machine starts with 1, 1.
     * SR_TEST_STALECOUNTS=1 (tests): this machine comes with 8 racers and no humans. */
    if (getenv("SR_TEST_STALECOUNTS")) { st32(GAME_TOP_MODE, 8u); st32(GAME_HUMAN_COUNT, 0u); }
    rt_log("[online] session start: the game's racer count was %u, its human count %u", ld32(GAME_TOP_MODE), ld32(GAME_HUMAN_COUNT));
    if (!getenv("SR_TEST_STALE")) { st32(GAME_TOP_MODE, 1u); st32(GAME_HUMAN_COUNT, 1u); }
    /* rand() at 8003C88C uses the small-data word at r13 - 0x7E48.
     * Offline menus can have consumed arbitrary numbers of draws. */
    if (native_seed_addr >= 0x80000000u && native_seed_addr < 0x81800000u)
        st32(native_seed_addr, online_race_seed(0));
    st32(0x8021BB64u, 0); /* the scene step copied on entry to Normal Race */
    press_frame = 0;
    memset(&live, 0, sizeof live);
    online_choices = online_options = 0;
    mode_select_online(0);
    {   /* game time: on for the session, and moved far forward at the same frame on every machine (cpu.c) */
        int ppc_detclock(void); uint64_t ppc_detclock_base(void); void ppc_detclock_session(uint64_t before);
        uint64_t before = ppc_detclock() ? ppc_detclock_base() : rt_ticks();
        ppc_detclock_force();
        if (!getenv("SR_TEST_STALE")) { void dsp_ax_sync(int on); dsp_ax_sync(1); }  /* audio mixed at a fixed point (dsp.c) */
        if (!getenv("SR_TEST_STALE") && !getenv("SR_TEST_NOJUMP")) {  /* tests: the old behaviour */
            ppc_detclock_session(before);
            timers_align(before);
        }
    }
    { void di_set_immediate(int on); di_set_immediate(1); }  /* disc timing apart from the music stream (di.c) */
    { void ai_det_align(void); ai_det_align(); }  /* the audio interrupts' rhythm in the same phase (dsp.c) */
    g_active = g_online_save = g_online_rules = 1;
    rt_log("[online] native session at Mode Select, seat %d; %s tracks, room seed %04X", g_me + 1, g_room_full ? "full" : "light", g_room_seed);
    log_room_rules();
}

/* ---- SR_AUTO_ONLINE=host|join (tests): the game drives itself through the in-game Online flow, on any save and any
 * device, with no scripted route: at Mode Select it opens Online and hosts a public room or quick-joins one, readies
 * up, the host starts once two players are ready, and in the session every machine taps A (track vote, Player
 * Entry). Outside Mode Select it taps START / A to get there. After a session ends it starts over. For looping a
 * PC against a console over the real server (the desync of 2026-12-17 only shows there). ---- */
static int auto_mode(void) {
    static int m = -1;
    if (m < 0) { const char* e = getenv("SR_AUTO_ONLINE"); m = !e ? 0 : !strcmp(e, "host") ? 1 : !strcmp(e, "join") ? 2 : !strcmp(e, "browse") ? 3 : !strcmp(e, "look") ? 4 : 0; }  /* browse: join from the room list */
    return m;
}
static int auto_players(void) {  /* SR_AUTO_PLAYERS=<2-8>: the room's size; the host starts when it is full */
    static int n = -1;
    if (n < 0) { const char* e = getenv("SR_AUTO_PLAYERS"); n = e ? atoi(e) : 2; if (n < 2) n = 2; if (n > 8) n = 8; }
    return n;
}
static unsigned auto_t;
static int auto_done(void) {  /* SR_AUTO_ONCE=1: one session, then hands off (to look at the menu it returns to) */
    static int once = -1, had;
    if (once < 0) once = getenv("SR_AUTO_ONCE") != NULL;
    if (g_net && !g_net_ended) had = 1;
    return once && had && !(g_net && !g_net_ended);
}
static void auto_online_tick(void) {  /* once a frame, with live_poll */
    if (!auto_mode()) return;
    auto_t++;
    if (auto_t % 120 == 0) {  /* a file named auto-quit.txt in the game folder closes the game (a console nobody touches) */
        FILE* q = fopen("auto-quit.txt", "rb");
        if (q) { fclose(q); remove("auto-quit.txt"); rt_log("[auto] auto-quit.txt: closing"); rt_exit(0); }
    }
    if (g_net && !g_net_ended) {  /* SR_AUTO_SHOT=<session frame>[,...]: a picture of the game at those frames */
        static int shots[8], nshots = -1;
        if (nshots < 0) {
            nshots = 0;
            for (const char* e = getenv("SR_AUTO_SHOT"); e && *e && nshots < 8; ) {
                char* end; shots[nshots++] = (int)strtol(e, &end, 10);
                e = *end == ',' ? end + 1 : NULL;
            }
        }
        {   /* SR_AUTO_LEAVE=<session frame>: this player leaves there, as the F1 menu's Return to Main Menu does */
            static int leave = -1;
            if (leave < 0) { const char* e = getenv("SR_AUTO_LEAVE"); leave = e ? atoi(e) : 0; }
            {   /* SR_AUTO_SLOW=<ms>: this game loses that much time every frame of a race (a device below 60 fps) */
                static int slow = -1;
                if (slow < 0) { const char* e = getenv("SR_AUTO_SLOW"); slow = e ? atoi(e) : 0; }
                if (slow && menu_screen(NULL) < 0) { uint64_t t0 = platform_now_ns(); while (platform_now_ns() - t0 < (uint64_t)slow * 1000000ull) {} }
            }
            {   /* SR_AUTO_STALL=<session frame>: this game stops for 9 s there (a phone that falls behind) */
                static int stall = -1;
                if (stall < 0) { const char* e = getenv("SR_AUTO_STALL"); stall = e ? atoi(e) : 0; }
                if (stall && (int)g_frame == stall) { stall = 0; rt_log("[auto] stalling for 9 s at frame %u", g_frame); uint64_t t0 = platform_now_ns(); while (platform_now_ns() - t0 < 9000000000ull) {} }
            }
            static int die = -1;  /* SR_AUTO_DIE=<session frame>: the game is gone at once, no goodbye (a crash, a closed app) */
            if (die < 0) { const char* e = getenv("SR_AUTO_DIE"); die = e ? atoi(e) : 0; }
            if (die && (int)g_frame == die) { rt_log("[auto] gone at frame %u without a goodbye", g_frame); _exit(0); }
            if (leave && (int)g_frame == leave) { void netplay_online_exit(void); rt_log("[auto] leaving at frame %u", g_frame); netplay_online_exit(); return; }
        }
        for (int i = 0; i < nshots; i++) if ((int)g_frame == shots[i]) { void overlay_request_screenshot(void); overlay_request_screenshot(); }
    }
    if (g_net && !g_net_ended) return;                 /* in a session: only the pad taps */
    if (g_native_restore) return;                      /* on the way back to the menu */
    if (auto_done()) return;
    if (auto_mode() == 4) {  /* look: open the Online page, take a picture, move into Race Settings, another picture */
        static unsigned at;
        void overlay_request_screenshot(void);
        if (menu_screen(NULL) != 0x0F) return;
        if (!at) { if (auto_t % 180 == 0) { at = auto_t; online_choices = 1; online_choice = ONLINE_QUICK; online_hint(); } return; }
        unsigned k = auto_t - at;
        if (k == 60 || k == 200 || k == 320) overlay_request_screenshot();
        if (k == 120) { online_choice = ONLINE_OPTIONS; online_options = 1; online_option = 0; online_hint(); }
        if (k == 240) { online_option = 5; online_hint(); }
        return;
    }
    if (!live.active) {
        if (menu_screen(NULL) == 0x0F && auto_t % 180 == 0) {
            if (!g_settings.online_name[0]) snprintf(g_settings.online_name, sizeof g_settings.online_name, "%s", auto_mode() == 1 ? "AutoHost" : "AutoGuest");
            online_choices = 1;
            online_choice = getenv("SR_AUTO_LOCAL") ? ONLINE_LOCAL : auto_mode() == 1 ? ONLINE_CREATE : auto_mode() == 3 ? ONLINE_BROWSE : ONLINE_QUICK;
            lan_set_room_limit(small_console() ? 4 : LAN_MAX_PLAYERS);  /* as the menu does */
            rt_log("[auto] opening Online: %s", auto_mode() == 1 ? "host a public room" : "quick race");
            live_open();
        }
        return;
    }
    if (!live.opened || auto_t % 60) return;
    const char* local = getenv("SR_AUTO_LOCAL");  /* Local Network Play; a guest types this address in the field */
    if (local) {
        void nedit_test_type(const char* s);
        void overlay_request_screenshot(void);
        static int typed;
        const LanLobby* v = live.room;
        if (live.editing == EDIT_IP) {
            if (typed == 1) { typed = 2; nedit_test_type(local); overlay_request_screenshot(); }
            else if (typed == 2) { typed = 3; overlay_request_screenshot(); }
            else if (typed == 3) { typed = 4; nedit_test_type("\n"); }
        } else if (v && v->state == LAN_IDLE && !v->error[0] && live.rows[0].action != L_EXIT) {
            if (auto_mode() == 1) { live.cursor = 0; live_accept(0); }
            else if (!typed) { typed = 1; live.cursor = 1; live_accept(0); }
        } else if (v && v->state == LAN_HOSTING && v->players >= auto_players()) lan_lobby_start();
        return;
    }
    const RelayInfo* r = relay_info();
    if (!r->in_room) {
        if (auto_mode() == 3)  /* the first room in the list that can be joined */
            for (int i = 0; i < live.count; i++)
                if (live.rows[i].action == L_JOIN) { live.cursor = i; rt_log("[auto] joining \"%s\" from the room list", live.rows[i].label); live_accept(0); break; }
        if (auto_mode() == 3 && live.active && live.count > 0 && auto_t % 600 == 0) {  /* rooms stay closed to this player: what the list says about them */
            void overlay_request_screenshot(void);
            for (int i = 0; i < live.count; i++) rt_log("[auto] room list row %d: \"%s\"", i, live.rows[i].label);
            overlay_request_screenshot();
        }
        return;
    }
    if (r->seat >= 0 && r->seat < RELAY_SEATS && !r->ready[r->seat]) { relay_set_ready(1); rt_log("[auto] ready"); return; }
    if (r->seat == 0 && r->count >= auto_players()) {  /* seat 1 hosts, also when the server paired two searching players */
        int all = 1;
        for (int i = 0; i < RELAY_SEATS; i++) if (r->used[i] && !r->ready[i]) all = 0;
        if (all) { rt_log("[auto] starting the room (%d players)", r->count); lan_lobby_start(); }
    }
}
static void auto_online_pad(GcPad* p) {  /* the local controller, each time it is sampled */
    if (!auto_mode() || !p) return;
    if (auto_pre && !g_vote_on) return;
    if (auto_done()) return;
    {   /* SR_AUTO_WAIT=<seconds>: touch nothing at first (the title screen's demo race plays, as on a console left alone) */
        static int wait = -1;
        if (wait < 0) { const char* e = getenv("SR_AUTO_WAIT"); wait = e ? atoi(e) * 60 : 0; }
        if ((int)auto_t < wait) return;
    }
    int sc = menu_screen(NULL);
    if (g_net && !g_net_ended) {
        {   /* SR_AUTO_PICK=random (tests, below): what Random gave, once per race */
            static unsigned race_at; static int told, rnd = -1;
            if (rnd < 0) { const char* e = getenv("SR_AUTO_PICK"); rnd = e && !strcmp(e, "random"); }
            if (sc >= 0) { race_at = 0; told = 0; }
            else if (rnd && !told) {
                uint32_t r = racer_for_port(g_me);
                if (!race_at) race_at = auto_t;
                if (r && auto_t - race_at > 600) { told = 1; rt_log("[auto] random gave character %u, gear %u", ld8(r + 0xBAu), ld8(r + 0xBBu)); }
            }
        }
        {   /* SR_AUTO_STORY=<n> (tests): on Mode Select the host goes DOWN n rows (1 = Story Mode, 2 = Tag Mode,
             * 3 = Survival) and takes the room in; the A presses below carry it on. SR_AUTO_STARTKEY=<n>: this
             * player presses START every n frames while no menu is up (a player trying to skip a story scene). */
            static int story = -1, every; static unsigned mm_at;
            if (story < 0) { const char* s = getenv("SR_AUTO_STORY"); story = s ? (atoi(s) > 0 ? atoi(s) : 1) : 0; const char* e = getenv("SR_AUTO_STARTKEY"); every = e ? atoi(e) : 0; }
            if (every > 0 && sc < 0 && auto_t % (unsigned)every < 4) p->buttons |= 0x1000;
            {   /* SR_AUTO_SUB=<rows> (tests): on the Normal Race menu the host goes DOWN that many rows (2 = World
                 * Grand Prix) before A */
                static int sub = -1; static unsigned sub_at;
                if (sub < 0) { const char* e = getenv("SR_AUTO_SUB"); sub = e ? atoi(e) : 0; }
                if (sub > 0 && (sc == 0x10 || sc == 0x14)) {  /* 0x14: the Survival menu (1 = Battle Stage) */
                    if (!sub_at) sub_at = auto_t;
                    unsigned t = auto_t - sub_at;
                    for (int i = 0; i < sub; i++) if (t >= 60u + 30u * (unsigned)i && t < 64u + 30u * (unsigned)i) p->buttons |= 0x0004;
                    if (t >= 90u + 30u * (unsigned)sub && t < 94u + 30u * (unsigned)sub) p->buttons |= 0x0100;
                    return;
                }
                if (sc != 0x10 && sc != 0x14) sub_at = 0;
            }
            {   /* SR_AUTO_CPUMENU=<n> (tests): on a room's Mode Select the host goes RIGHT to CPU Difficulty, presses A n times and
                 * goes LEFT to the rows again; the A presses below carry it on. Once a visit. */
                static int times = -1; static unsigned at;
                if (times < 0) { const char* e = getenv("SR_AUTO_CPUMENU"); times = e ? atoi(e) : 0; }
                if (sc != 0x0F) at = 0;
                else if (times > 0) {
                    if (!at) at = auto_t;
                    const unsigned t = auto_t - at, end = 150u + 30u * (unsigned)times;
                    if (t >= 60u && t < 64u) p->buttons |= 0x0002;
                    for (int i = 0; i < times; i++) if (t >= 120u + 30u * (unsigned)i && t < 124u + 30u * (unsigned)i) p->buttons |= 0x0100;
                    if (t >= end && t < end + 4u) p->buttons |= 0x0001;
                    if (t < end + 40u) return;
                }
            }
            if (story && sc == 0x0F) {
                if (!mm_at) mm_at = auto_t;
                unsigned t = auto_t - mm_at;
                for (int i = 0; i < story; i++) if (t >= 60u + 30u * (unsigned)i && t < 64u + 30u * (unsigned)i) p->buttons |= 0x0004;
                if (t >= 90u + 30u * (unsigned)story && t < 94u + 30u * (unsigned)story) p->buttons |= 0x0100;
                return;
            }
            mm_at = 0;
        }
        {   /* SR_AUTO_CPU=1: a fill-in player; the game's CPU drives its racer in races (netplay.c PAD_SEAT_CPU) */
            {   /* SR_AUTO_DRIVE=1: this player drives like a person in races: the stick wanders, jumps, boosts, drifts
                 * and tricks at random moments (the same sequence every run). A CPU-driven fill-in never showed the
                 * differences a human racer on Running Gear triggers on other machines. */
                static int drive = -1; static uint32_t rng = 0x2F6E2B1u; static int steer, hold_a, hold_b, hold_l, hold_r;
                if (drive < 0) { const char* e = getenv("SR_AUTO_DRIVE"); drive = e && *e && *e != '0'; }
                {   /* SR_AUTO_FINISHSTART=1: after this player's racer finished, press START now and then (a player
                     * mashing to move on; it must not open the pause menu while others race) */
                    static int fs = -1;
                    if (fs < 0) fs = getenv("SR_AUTO_FINISHSTART") != NULL;
                    uint32_t me_racer = racer_for_port(g_me);
                    if (fs && sc < 0 && me_racer && ld8(me_racer + 0xBCu) && auto_t % 60 < 3) p->buttons |= 0x1000;
                }
                {   /* SR_AUTO_CHARGE=1: hold B through the countdown (the Running Shoes' start charge) */
                    static int chg = -1;
                    if (chg < 0) chg = getenv("SR_AUTO_CHARGE") != NULL;
                    int shoes_countdown_active(void);
                    if (chg && sc < 0 && shoes_countdown_active()) { p->buttons |= 0x0200; return; }
                }
                if (drive && sc < 0) {
                    rng = rng * 1664525u + 1013904223u;
                    uint32_t r = rng >> 8;
                    if (r % 40 == 0) steer = (int)(r >> 8) % 201 - 100;
                    if (r % 90 == 1) hold_a = 4 + (int)(r >> 10) % 50;
                    if (r % 240 == 2) hold_b = 2 + (int)(r >> 10) % 30;
                    if (r % 200 == 3) { hold_l = 10 + (int)(r >> 10) % 60; hold_r = 0; }
                    if (r % 200 == 4) { hold_r = 10 + (int)(r >> 10) % 60; hold_l = 0; }
                    p->stick_x = (uint8_t)(128 + steer); p->stick_y = 228;
                    if (hold_a > 0) { hold_a--; p->buttons |= 0x0100; }
                    if (hold_b > 0) { hold_b--; p->buttons |= 0x0200; }
                    if (hold_l > 0) { hold_l--; p->buttons |= 0x0040; p->trig_l = 255; }
                    if (hold_r > 0) { hold_r--; p->buttons |= 0x0020; p->trig_r = 255; }
                    {   /* SR_AUTO_FLY=1: in the air B stays down and the stick is pulled back, pushed or level in turn (the Cyclone flies) */
                        static int fly = -1, up; static unsigned flown;
                        if (fly < 0) fly = getenv("SR_AUTO_FLY") != NULL;
                        const uint32_t mine = fly ? racer_for_port(g_me) : 0, st = mine ? ld8(mine + 0x1034u) : 0;
                        up = (st >= 6u && st <= 13u) || st == 19u ? up + 1 : 0;
                        if (up > 14) { p->buttons |= 0x0200; p->stick_y = (uint8_t)(++flown % 200 < 110 ? 40 : flown % 200 < 160 ? 128 : 200); }
                    }
                    {   /* SR_AUTO_Y=1: Y held five seconds in every ten (Turbulence with Y, turb_button.c) */
                        static int y = -1;
                        if (y < 0) y = getenv("SR_AUTO_Y") != NULL;
                        if (y && auto_t % 600 < 300) p->buttons |= 0x0800;
                    }
                    return;
                }
            }
            static int cpu = -1;
            if (cpu < 0) cpu = getenv("SR_AUTO_CPU") != NULL;
            if (cpu && sc < 0) {
                p->buttons |= 0x0080;
                {   /* the end of the race (a CPU-driven racer ignores the presses before it) */
                    unsigned k = auto_t % 150;
                    if (k >= 110 && k < 113) p->buttons |= 0x0100;  /* A: past the results, then Back to Menu (the only entry online) */
                }
            }
        }
        {   /* SR_AUTO_VOTE=9: at the track vote go DOWN to the second course of the pair (track 9) and vote for it;
             * unset = A on track 1. Players voting for different halves of a pair is the user's failing case. */
            static int vote = -1; static unsigned vote_at;
            static int all, was_on, votes;  /* SR_AUTO_VOTE=all[,<first>]: track 1 (or <first>), 2, ... 16, 1, ... one after the other */
            if (vote < 0) {
                const char* e = getenv("SR_AUTO_VOTE");
                all = e && !strncmp(e, "all", 3);
                if (all && e[3] == ',' && atoi(e + 4) >= 1) votes = atoi(e + 4) - 1;
                vote = e && !all ? atoi(e) : 0;
            }
            if (all && g_vote_on && !was_on) vote = votes++ % 16 + 1;
            was_on = g_vote_on;
            if (g_vote_on && !auto_pre) return;  /* the game itself gets nothing from this player during a vote */
            if (!g_vote_on) vote_at = 0;
            else if (vote > 1 && vote <= 16) {  /* any track: from track 1, RIGHT along the row, DOWN through the plates */
                if (!vote_at) vote_at = auto_t;
                unsigned v = auto_t - vote_at;
                int k = (vote - 1) % 8, col = k % 4, rows = (k / 4) * 2 + (vote > 8);
                if (!g_vote_result) {
                    for (int i = 0; i < col; i++) if (v >= 40u + 20u * (unsigned)i && v < 45u + 20u * (unsigned)i) p->buttons |= 0x0002;
                    for (int i = 0; i < rows; i++) {
                        unsigned at = 40u + 20u * (unsigned)(col + i);
                        if (v >= at && v < at + 5u) p->buttons |= 0x0004;
                    }
                    unsigned ok = 80u + 20u * (unsigned)(col + rows);
                    if (v >= ok && v < ok + 5u) p->buttons |= 0x0100;
                }
                return;
            }
        }
        unsigned k = auto_t % 150;
        static unsigned entry_at;  /* auto_t when Player Entry opened */
        static int shoes = -1;     /* SR_AUTO_SHOES=0: default boards; else host Sonic's Shoes, guests Shadow's Shoes */
        if (shoes < 0) { const char* e = getenv("SR_AUTO_SHOES"); shoes = !e || atoi(e); }
        if (sc != 0x18) entry_at = 0;
        else if (!entry_at) entry_at = auto_t;
        unsigned entry = entry_at ? auto_t - entry_at : 0;
        {   /* SR_AUTO_PICKDELAY=<frames>: this player starts its Player Entry presses that much later (a slow guest) */
            static int pd = -1;
            if (pd < 0) { const char* e = getenv("SR_AUTO_PICKDELAY"); pd = e ? atoi(e) : 0; }
            if (pd > 0 && sc == 0x18) { if (entry < (unsigned)pd) return; entry -= (unsigned)pd; }
        }
        {   /* SR_AUTO_PICK=random (tests): R on the character grid (the game's Random), then A for the racer and the gear it gave */
            static int rnd = -1;
            if (rnd < 0) { const char* e = getenv("SR_AUTO_PICK"); rnd = e && !strcmp(e, "random"); }
            if (rnd && sc == 0x18 && entry < 420) {
                if (auto_mode() != 1 && entry >= 40 && entry < 45) p->buttons |= 0x0100;
                if (entry >= 110 && entry < 115) { p->buttons |= 0x0020; p->trig_r = 255; }
                if ((entry >= 220 && entry < 225) || (entry >= 340 && entry < 345)) p->buttons |= 0x0100;
                return;
            }
        }
        /* SR_AUTO_PICK=<character 0-15 on the grid, 16-23 = the added characters' row>,<gear steps: + right / - left>[,soap] (tests: every window its own
         * racer; user 2026-12-19). On the user's card: Sonic 0,-1 = Sonic's Shoes (",soap": X = Soap Shoes); Shadow 10,3 =
         * Shadow's Shoes; Shadow 10,19 = Chaos Emerald (Super Shadow). Host and guests alike; a guest first joins. */
        static int pick_c = -2, pick_g, pick_soap, pick_nojoin;  /* ",nojoin": the seat is already in (8-seat rooms) */
        if (pick_c == -2) {
            const char* e = getenv("SR_AUTO_PICK");
            pick_c = -1;
            if (e && *e) { pick_c = atoi(e); const char* q = strchr(e, ','); pick_g = q ? atoi(q + 1) : 0; pick_soap = strstr(e, "soap") != NULL; pick_nojoin = strstr(e, "nojoin") != NULL; }
        }
        if (sc == 0x18 && pick_c >= 0 && pick_c < 24) {
            const int guest = auto_mode() != 1 && !pick_nojoin, row = pick_c / 8, col = pick_c % 8, n = pick_g < 0 ? -pick_g : pick_g;
            unsigned t = 100, char_a = 100u + 25u * (unsigned)(row + col) + 50u, gear0 = char_a + 60u,
                     gear_end = gear0 + 12u * (unsigned)n, soap_at = gear_end + 30u, gear_a = gear_end + 70u;
            if (entry < gear_a + 20u) {
                if (guest && entry >= 40 && entry < 45) p->buttons |= 0x0100;  /* join */
                for (int i = 0; i < row + col; i++, t += 25)
                    if (entry >= t && entry < t + 5u) p->buttons |= i < row ? 0x0004 : 0x0002;
                if (entry >= char_a && entry < char_a + 5u) p->buttons |= 0x0100;
                for (int i = 0; i < n; i++) {
                    unsigned at = gear0 + 12u * (unsigned)i;
                    if (entry >= at && entry < at + 6u) p->stick_x = pick_g > 0 ? 255 : 1;
                }
                if (pick_soap && entry >= soap_at && entry < soap_at + 5u) p->buttons |= 0x0400;  /* X: Soap Shoes */
                if (entry >= gear_a && entry < gear_a + 5u) p->buttons |= 0x0100;
                return;
            }
        }
        if (sc == 0x18 && shoes && pick_c < 0 && entry < 520) {
            /* host: A (Sonic), stick left once (Sonic's Shoes), A. guest: A (join), DOWN, RIGHT x2 (Shadow), A, stick
             * right three times (his Shoes), A. btn 0xFFFF / 0xFFFE = the stick right / left (the D-pad is often lost
             * on the gear list) */
            static const struct AutoStep { uint16_t at, btn; } host[] = {{90,0x0100},{200,0xFFFE},{330,0x0100},{0,0}},
                guest[] = {{40,0x0100},{100,0x0004},{125,0x0002},{150,0x0002},{200,0x0100},{260,0xFFFF},{295,0xFFFF},{330,0xFFFF},{400,0x0100},{0,0}};
            for (const struct AutoStep* q = auto_mode() == 1 ? host : guest; q->at; q++) {
                if (entry < q->at || entry >= q->at + (q->btn >= 0xFFFE ? 10u : 5u)) continue;
                if (q->btn == 0xFFFF) p->stick_x = 255;
                else if (q->btn == 0xFFFE) p->stick_x = 1;
                else p->buttons |= q->btn;
            }
            return;
        }
        {   /* SR_AUTO_MENUWAIT=<session frames>: stay on Mode Select that long, the cursor two rows down and back (to
             * look at the menu as a room shows it) */
            static int mw = -1;
            if (mw < 0) { const char* e = getenv("SR_AUTO_MENUWAIT"); mw = e ? atoi(e) : 0; }
            int f = (int)g_frame;
            if (sc == 0x0F && f < mw) {
                {   /* SR_AUTO_BACK=<session frame>: Back is pressed there, on Mode Select (leaves the room) */
                    static int back = -1;
                    if (back < 0) { const char* e = getenv("SR_AUTO_BACK"); back = e ? atoi(e) : 0; }
                    if (back && f >= back && f < back + 4) p->buttons |= 0x0200;
                }
                if ((f >= 60 && f < 64) || (f >= 90 && f < 94)) p->buttons |= 0x0004;
                if ((f >= mw - 80 && f < mw - 76) || (f >= mw - 50 && f < mw - 46)) p->buttons |= 0x0008;
                return;
            }
        }
        if (sc >= 0 && (sc != 0x18 || (!shoes && pick_c < 0)) && (k < 6 || (k >= 50 && k < 56))) p->buttons |= 0x0100;   /* A through the session's menus */
        if (sc == 0x18 && k >= 100 && k < 106) p->buttons |= 0x1000;         /* START: Player Entry begins the race */
        return;
    }
    if (live.active || sc == 0x0F || g_native_restore) return;
    unsigned k = auto_t % 180;
    if (k < 6) p->buttons |= 0x1000;        /* START: title, press-start screens */
    else if (k >= 90 && k < 96) p->buttons |= 0x0100;  /* A: the first choice of each menu on the way */
}
