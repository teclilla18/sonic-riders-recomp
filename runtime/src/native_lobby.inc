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
    char input[LAN_NAME];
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
                           live.editing == EDIT_IP ? "0123456789." : "0123456789";
        live_row(L_DONE, live.input[0] ? live.input : live.editing == EDIT_NAME ? "Player Name" : "Enter");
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
        for (int i = 0; i < seats && i < LAN_MAX_PLAYERS; ++i) {
            int used = server ? r->used[i] : i < v->players;
            const char* name = server ? r->names[i] : v->names[i];
            LiveRow* row = live_row(L_NONE, "");
            row->seat = i + 1;
            snprintf(row->label, sizeof row->label, "%d %s%.14s", i + 1,
                     !i ? "Host " : used && server && r->ready[i] ? "Ready " : "", used ? name : "Open");
        }
        hint = 20;
    } else if (online_choice == ONLINE_LOCAL) {
        live_row(L_HOST, "Host Race");
        live_row(L_ENTER, "Enter IP");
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
            snprintf(row->label, sizeof row->label, "%.12s %d/%d", r->rooms[i].host,
                     r->rooms[i].players, r->rooms[i].seats);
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
static void live_connection_lost(void) {
    press_frame = 0;
    online_choices = online_capacity = online_options = 0;
    live_exit();
    mode_select_online(1);
    online_loading_set(0);
    overlay_set_banner("Connection lost. Choose Online to try again.");
    rt_log("[online] connection lost, back at Mode Select");
}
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
            if (n < sizeof live.input - 1) {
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

static void live_poll(void) {
    if (!live.active) return;
    if (menu_screen(NULL) != 0x0F) {
        live_exit();
        online_choices = online_options = 0;
        mode_select_online(0);
        return;
    }
    if (live.failed) { live_connection_lost(); return; }
    if (!live.opened) return;
    const LanLobby* v = live.room = lan_lobby_poll();
    if (v->error[0] || (lan_lobby_relay() && relay_info()->error[0])) {
        live_connection_lost();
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
        if (online_choice == ONLINE_BROWSE && platform_now_ns() >= live.refresh) {
            lan_lobby_relay_list(live.page);
            live.refresh = platform_now_ns() + 3000000000ull;
        }
    }
    if (!v->ready) { live_rows(); return; }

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
    native_save_keep();
    /* The host fixes its own rules BEFORE it connects: net_connect() sends them to the guests (WELCOME), and an
     * unfixed rule can read differently at that moment than the value fixed afterwards. Super Sonic flight did: with
     * the fixed clock already on (Time Attack uploads) settings_super_flight() says off until it is fixed, so the
     * host sent "off" and then raced with "on" (user's PC host + OLED guest, 2026-12-17: desync at the stage load,
     * frames 9599 and 1579). */
    if (!v->me) {
        settings_fix_ring_cap(settings_ring_cap());
        settings_fix_boost_hold(settings_boost_hold());
        settings_fix_ring_replenish(settings_ring_replenish());
        settings_fix_super_flight(settings_super_flight_setting());
        settings_fix_super_classic(settings_super_classic_setting());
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
    /* rand() at 8003C88C uses the small-data word at r13 - 0x7E48.
     * Offline menus can have consumed arbitrary numbers of draws. */
    if (native_seed_addr >= 0x80000000u && native_seed_addr < 0x81800000u)
        st32(native_seed_addr, online_race_seed(0));
    st32(0x8021BB64u, 0); /* the scene step copied on entry to Normal Race */
    press_frame = 0;
    memset(&live, 0, sizeof live);
    online_choices = online_options = 0;
    mode_select_online(0);
    ppc_detclock_force();
    { void di_set_immediate(int on); di_set_immediate(1); }  /* disc timing apart from the music stream (di.c) */
    { void ai_det_align(void); ai_det_align(); }  /* the audio interrupts' rhythm in the same phase (dsp.c) */
    g_active = g_online_save = g_online_rules = 1;
    rt_log("[online] native session at Mode Select, seat %d", g_me + 1);
}
