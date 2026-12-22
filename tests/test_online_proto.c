/* Every message of common/net/proto: what is written is read back the same, and what was never written (noise, cut-off
 * and bent messages) is refused or at least harmless: whatever a reader accepts, a writer could have produced. */
#include "players_fixture.h"
#include "net/proto.h"

typedef union any {
    proto_hello hello; proto_welcome welcome; proto_ready ready; proto_enter enter; proto_roster roster; proto_input input;
    proto_self self; proto_body body; proto_world world; net_actor actor; sim_cmd cmd; sim_event event;
    proto_chat chat; proto_info info; proto_pings pings; proto_admin admin;
    item_stack stack; proto_things things; net_thing thing; proto_shots shots;
    own_bag bag; own_craft craft; own_know know; float skill[SKILL_COUNT]; own_misc misc; own_box box_; own_panel panel;
} any;
enum { K_HELLO, K_WELCOME, K_READY, K_ENTER, K_ROSTER, K_INPUT, K_SELF, K_BODY, K_WORLD, K_PLAYER, K_CREATURE, K_CMD, K_EVENT, K_CHAT, K_INFO, K_PINGS, K_ADMIN,
       K_STACK, K_THINGS, K_THING, K_THING_LAST = K_THING + TK_COUNT - 1, K_BAG, K_CRAFT, K_KNOW, K_SKILL, K_MISC, K_BOX, K_PANEL, K_SHOTS, KINDS };
static const char *const kind_names[KINDS] = { "hello", "welcome", "ready", "enter", "roster", "input", "self", "body", "world", "player", "creature", "command", "event", "chat", "info", "pings", "admin",
                                                 "stack", "things", "piece", "device", "link", "container", "drop", "node", "bag", "craft queue", "research", "skills", "own rest", "open container", "open device", "shots" };

static void code(bitio *b, int kind, any *m, const content *c) {
    switch (kind) {
    case K_HELLO: proto_hello_x(b, &m->hello); break;
    case K_WELCOME: proto_welcome_x(b, &m->welcome); break;
    case K_READY: proto_ready_x(b, &m->ready); break;
    case K_ENTER: proto_enter_x(b, &m->enter); break;
    case K_ROSTER: proto_roster_x(b, &m->roster); break;
    case K_INPUT: proto_input_x(b, &m->input); break;
    case K_SELF: proto_self_x(b, &m->self); break;
    case K_BODY: proto_body_x(b, &m->body, c); break;
    case K_WORLD: proto_world_x(b, &m->world); break;
    case K_PLAYER: proto_actor_x(b, &m->actor, NK_PLAYER, AG_ALL, c); break;
    case K_CREATURE: proto_actor_x(b, &m->actor, NK_CREATURE, AG_ALL, c); break;
    case K_CMD: proto_cmd_x(b, &m->cmd); break;
    case K_CHAT: proto_chat_x(b, &m->chat); break;
    case K_INFO: proto_info_x(b, &m->info); break;
    case K_PINGS: proto_pings_x(b, &m->pings); break;
    case K_ADMIN: proto_admin_x(b, &m->admin); break;
    case K_STACK: proto_stack_x(b, &m->stack, c); break;
    case K_THINGS: proto_things_x(b, &m->things); break;
    case K_BAG: proto_own_bag_x(b, &m->bag, c); break;
    case K_CRAFT: proto_own_craft_x(b, &m->craft, c); break;
    case K_KNOW: proto_own_know_x(b, &m->know, c); break;
    case K_SKILL: proto_own_skill_x(b, m->skill); break;
    case K_MISC: proto_own_misc_x(b, &m->misc); break;
    case K_BOX: proto_own_box_x(b, &m->box_, c); break;
    case K_PANEL: proto_own_panel_x(b, &m->panel, c); break;
    case K_SHOTS: proto_shots_x(b, &m->shots, c); break;
    case K_EVENT: proto_event_x(b, &m->event); break;
    default: proto_thing_x(b, kind - K_THING, &m->thing, c); break;
    }
}

static float some(rng *r, float lo, float hi) { return rng_range(r, lo, hi); }
static vec3 somewhere(rng *r) { return v3(some(r, -2000, 2000), some(r, 0, 300), some(r, -2000, 2000)); }
static u16 some_item(rng *r) { return rng_u32(r) % 4 ? (u16)(rng_u32(r) % (u32)C.item_count) : NONE16; }
static void some_name(rng *r, char *out, size_t cap) {
    static const char *const names[] = { "", "Ada", "Bob the Builder", "Zoë", "名前", "a name of twenty-three" };
    snprintf(out, cap, "%s", names[rng_u32(r) % COUNT(names)]);
}
static sim_input some_input(rng *r) {
    return (sim_input){ .move_x = some(r, -1, 1), .move_z = rng_u32(r) % 2 ? 1 : some(r, -1, 1), .yaw = some(r, -3, 3), .pitch = some(r, -1.5f, 1.5f),
                        .jump = rng_u32(r) & 1, .sprint = rng_u32(r) & 1, .crouch = rng_u32(r) & 1, .attack = rng_u32(r) & 1, .aim = rng_u32(r) & 1 };
}
static item_stack some_stack(rng *r) {
    if (rng_u32(r) % 3 == 0) return EMPTY_STACK;
    item_stack st = EMPTY_STACK;
    st.item = (u16)(rng_u32(r) % (u32)C.item_count); st.count = (u16)(1 + rng_u32(r) % 200); st.durability = (u16)(rng_u32(r) % 1000); st.charge = (u16)(rng_u32(r) % 40);
    st.quality = (u8)rng_u32(r); st.material = rng_u32(r) % 2 ? 0xff : (u8)(rng_u32(r) % (u32)C.material_count); st.flags = (u8)(rng_u32(r) % 4);
    for (int i = 0; i < STACK_PARTS; i++) if (rng_u32(r) % 4 == 0) st.parts[i] = (part_ref){ (u16)(rng_u32(r) % (u32)C.item_count), rng_u32(r) % 2 ? 0xff : (u8)(rng_u32(r) % (u32)C.material_count), (u8)rng_u32(r) };
    return st;
}
static void make(rng *r, int kind, any *m) {
    memset(m, 0, sizeof *m);
    switch (kind) {
    case K_HELLO: m->hello = (proto_hello){ .version = rng_u32(r) % 65536, .content = (u64)rng_u32(r) << 32 | rng_u32(r) }; some_name(r, m->hello.name, sizeof m->hello.name); break;
    case K_WELCOME: m->welcome = (proto_welcome){ .seed = (u64)rng_u32(r) << 32 | rng_u32(r), .version = PROTO_VERSION, .rules = { .online = 1, .pvp = rng_u32(r) & 1, .raze = rng_u32(r) & 1 } }; break;
    case K_READY: m->ready = (proto_ready){ (u64)rng_u32(r) << 32 | rng_u32(r), (u64)rng_u32(r) << 32 | rng_u32(r) }; break;
    case K_ENTER: m->enter = (proto_enter){ rng_u32(r) % MAX_PLAYERS, rng_u32(r), (double)some(r, 0, 1e7f) }; break;
    case K_ROSTER: m->roster = (proto_roster){ .slot = rng_u32(r) % MAX_PLAYERS, .here = rng_u32(r) & 1, .role = (u8)(rng_u32(r) % 3), .crew = (u16)rng_u32(r), .ping_ms = (u16)(rng_u32(r) % 4096) }; some_name(r, m->roster.name, sizeof m->roster.name); break;
    case K_CHAT: m->chat = (proto_chat){ .from = rng_u32(r) % (MAX_PLAYERS + 1), .kind = (u8)(rng_u32(r) % CHAT_KINDS) }; snprintf(m->chat.text, sizeof m->chat.text, "%s", rng_u32(r) % 2 ? "Wer hat mein Öl? 油" : ""); break;
    case K_INFO: m->info = (proto_info){ .slots = (u16)(rng_u32(r) % (MAX_PLAYERS + 1)), .players = (u16)(rng_u32(r) % (MAX_PLAYERS + 1)), .rules = { .online = 1, .pvp = rng_u32(r) & 1 }, .locked = rng_u32(r) & 1, .role = (u8)(rng_u32(r) % 3) };
        some_name(r, m->info.name, sizeof m->info.name); snprintf(m->info.note, sizeof m->info.note, "%s", rng_u32(r) % 2 ? "Be kind. Raids at night." : ""); break;
    case K_PINGS: m->pings.count = rng_u32(r) % (MAX_PLAYERS + 1); for (u32 i = 0; i < m->pings.count; i++) { m->pings.slot[i] = (u8)(rng_u32(r) % MAX_PLAYERS); m->pings.ms[i] = (u16)(rng_u32(r) % 4096); } break;
    case K_ADMIN: snprintf(m->admin.line, sizeof m->admin.line, "%s", rng_u32(r) % 2 ? "give plank 20" : "time 12"); break;
    case K_INPUT:
        m->input = (proto_input){ .seq = rng_u32(r), .count = 1 + rng_u32(r) % PROTO_REPEAT, .view = rng_u32(r) };
        for (u32 i = 0; i < m->input.count; i++) m->input.in[i] = i && rng_u32(r) % 2 ? m->input.in[i - 1] : some_input(r);
        break;
    case K_SELF:
        m->self = (proto_self){ .pos = somewhere(r), .vel = v3(some(r, -9, 9), some(r, -30, 9), some(r, -9, 9)), .ground_normal = v3(0, 1, 0), .stamina = some(r, 0, 100), .fall_speed = some(r, 0, 30),
                                .swing = some(r, 0, 1), .reload = some(r, 0, 3), .draw = some(r, 0, 1), .grounded = rng_u32(r) & 1, .crouching = rng_u32(r) & 1, .sprinting = rng_u32(r) & 1,
                                .in_water = rng_u32(r) & 1, .dead = rng_u32(r) & 1, .sleeping = rng_u32(r) & 1, .hotbar = (u8)(rng_u32(r) % HOTBAR) };
        break;
    case K_BODY:
        m->body = (proto_body){ .life = { .health = some(r, 0, 100), .food = some(r, 0, 100), .water = some(r, 0, 100), .body_temp = some(r, 30, 41), .wetness = some(r, 0, 100), .toxicity = some(r, 0, 100),
                                          .radiation = some(r, 0, 100), .bleeding = some(r, 0, 100), .infection = some(r, 0, 100), .fracture = rng_u32(r) & 1, .sheltered = rng_u32(r) & 1,
                                          .air_temp = some(r, -40, 60), .armor = some(r, 0, 50), .insulation_cold = some(r, 0, 20), .insulation_heat = some(r, 0, 20) },
                                .carry_weight = some(r, 0, 80), .carry_max = some(r, 30, 90), .held = some_item(r), .spawn = somewhere(r) };
        for (int i = 0; i < WEAR_COUNT; i++) m->body.worn[i] = some_item(r);
        break;
    case K_WORLD:
        m->world = (proto_world){ .time = (double)some(r, 0, 1e7f), .climate_stage = (u8)(rng_u32(r) % 4) };
        m->world.weather.intensity = some(r, 0, 1); m->world.weather.wind = some(r, 0, 20); m->world.weather.wind_yaw = some(r, -3, 3); m->world.weather.cloud = some(r, 0, 1);
        m->world.weather.rain = some(r, 0, 1); m->world.weather.snow = some(r, 0, 1); m->world.weather.dust = some(r, 0, 1); m->world.weather.acid = some(r, 0, 1); m->world.weather.flood = some(r, 0, 3);
        break;
    case K_PLAYER: case K_CREATURE:
        m->actor = (net_actor){ .pos = somewhere(r), .vel = v3(some(r, -9, 9), some(r, -30, 9), some(r, -9, 9)), .yaw = some(r, -3, 3), .pitch = kind == K_PLAYER ? some(r, -1.5f, 1.5f) : 0,
                                .def = kind == K_PLAYER ? some_item(r) : (u16)(rng_u32(r) % (u32)C.creature_count), .flags = (u8)rng_u32(r), .anim = (u8)(rng_u32(r) % 16),
                                .draw = kind == K_PLAYER ? (u8)(rng_u32(r) % 16) : 0, .empty = kind == K_PLAYER && rng_u32(r) % 2 };
        for (int i = 0; i < WEAR_COUNT; i++) m->actor.worn[i] = kind == K_PLAYER ? some_item(r) : 0;
        break;
    case K_STACK: m->stack = some_stack(r); break;
    case K_SHOTS:
        m->shots = (proto_shots){ .tick = rng_u32(r), .all = rng_u32(r) & 1, .count = rng_u32(r) % (PROTO_SHOTS + 1) };
        for (u32 i = 0; i < m->shots.count; i++) m->shots.shot[i] = (net_shot){ .index = rng_u32(r) % MAX_PROJECTILES, .kind = (u8)(rng_u32(r) % (PROJ_FIRE + 1)), .from_player = (u8)(rng_u32(r) % 3), .owner = rng_u32(r) % 2 ? NOBODY : (u16)(rng_u32(r) % MAX_PLAYERS),
                                                                    .item = some_item(r), .pos = somewhere(r), .vel = v3(some(r, -900, 900), some(r, -200, 200), some(r, -900, 900)), .gravity = rng_u32(r) % 2 ? 9.81f : 0 };
        break;
    case K_THINGS: m->things = (proto_things){ .kind = rng_u32(r) % TK_COUNT, .cell = rng_u32(r) % THING_CELLS, .reset = rng_u32(r) & 1, .count = rng_u32(r) % 65536 }; break;
    case K_THING + TK_PIECE:
        m->thing = (net_thing){ .index = rng_u32(r) % MAX_PIECES, .used = rng_u32(r) % 4 != 0 };
        if (m->thing.used) m->thing.piece = (piece){ .def = (u16)(rng_u32(r) % (u32)C.piece_count), .used = 1, .open = (u8)(rng_u32(r) % 3), .on = rng_u32(r) & 1, .room_sides = (u8)rng_u32(r),
                                                     .device = rng_u32(r) % 2 ? NONE16 : (u16)(rng_u32(r) % MAX_DEVICES), .owner = rng_u32(r) % 2 ? NOBODY : (u16)(rng_u32(r) % MAX_PLAYERS), .base = NONE16,
                                                     .pos = somewhere(r), .yaw = some(r, -3, 3), .hp = some(r, 0, 500), .stability = some(r, 0, 1), .body = PHYS_NONE };
        break;
    case K_THING + TK_DEVICE:
        m->thing = (net_thing){ .index = rng_u32(r) % MAX_DEVICES, .used = rng_u32(r) % 4 != 0 };
        if (m->thing.used) m->thing.device = (device){ .used = 1, .kind = (u8)(rng_u32(r) % DEVICE_COUNT), .active = rng_u32(r) & 1, .starved = rng_u32(r) & 1, .piece = rng_u32(r) % MAX_PIECES,
                                                       .container = rng_u32(r) % 2 ? NONE16 : (u16)(rng_u32(r) % MAX_CONTAINERS), .filter = some_item(r), .satisfied = some(r, 0, 1), .fuel = rng_u32(r) % 2 ? some(r, 0, 300) : 0,
                                                       .aim_yaw = some(r, -3, 3), .aim_pitch = some(r, -1.5f, 1.5f), .target = rng_u32(r) % 2 ? NONE32 : rng_u32(r) % MAX_CREATURES, .queue = { { .count = (u16)(rng_u32(r) % 3) } } };
        break;
    case K_THING + TK_LINK:
        m->thing = (net_thing){ .index = rng_u32(r) % MAX_LINKS, .used = rng_u32(r) % 4 != 0 };
        if (m->thing.used) m->thing.link = (link){ 1, (u8)(rng_u32(r) % 3), (u16)(rng_u32(r) % MAX_DEVICES), (u16)(rng_u32(r) % MAX_DEVICES) };
        break;
    case K_THING + TK_BOX:
        m->thing = (net_thing){ .index = rng_u32(r) % MAX_CONTAINERS, .used = rng_u32(r) % 4 != 0 };
        if (m->thing.used) m->thing.box = (container){ .used = 1, .slots = (u8)(rng_u32(r) % (CONTAINER_SLOTS + 1)), .looted = rng_u32(r) & 1, .kind = (u8)(rng_u32(r) % 3), .owner = rng_u32(r) % 3 ? rng_u32(r) % MAX_CREATURES : NONE32,
                                                       .pos = somewhere(r), .player = rng_u32(r) % 2 ? NOBODY : (u16)(rng_u32(r) % MAX_PLAYERS) };
        break;
    case K_THING + TK_DROP:
        m->thing = (net_thing){ .index = rng_u32(r) % MAX_DROPS, .used = rng_u32(r) % 4 != 0 };
        if (m->thing.used) { m->thing.drop = (drop){ .used = 1, .stack = some_stack(r), .pos = somewhere(r) }; if (stack_empty(&m->thing.drop.stack)) m->thing.drop.stack = stack_make(&C, 3, 1, 50); }
        break;
    case K_THING + TK_NODE:
        m->thing = (net_thing){ .index = rng_u32(r) % MAX_NODES, .used = rng_u32(r) % 4 != 0 };
        if (m->thing.used) m->thing.node = (node_state){ .hp = some(r, 0, 400), .gone = rng_u32(r) & 1 };
        break;
    case K_BAG: for (int i = 0; i < OWN_SLOTS; i++) if (rng_u32(r) % 3 == 0) { m->bag.mask |= 1ull << i; m->bag.slot[i] = some_stack(r); } break;
    case K_CRAFT: for (int i = 0; i < QUEUE_LEN; i++) if (rng_u32(r) % 2) { m->craft.q[i].recipe = (u16)(rng_u32(r) % (u32)C.recipe_count); m->craft.q[i].count = (u16)(1 + rng_u32(r) % 20); m->craft.q[i].progress = some(r, 0, 60);
                                                                             for (int k = 0; k < 6; k++) m->craft.q[i].inputs[k] = some_stack(r); } break;
    case K_KNOW: for (int i = 0; i < MAX_RESEARCH; i++) m->know.known[i] = (u8)(rng_u32(r) % 3); for (int i = 0; i < MAX_ITEMS; i++) m->know.studied[i] = rng_u32(r) & 1; m->know.insight = rng_u32(r) >> (rng_u32(r) % 32); break;
    case K_SKILL: for (int i = 0; i < SKILL_COUNT; i++) m->skill[i] = some(r, 0, 100); break;
    case K_MISC: m->misc = (own_misc){ .bed_piece = rng_u32(r) % 2 ? NONE32 : rng_u32(r) % MAX_PIECES, .open_container = rng_u32(r) % 2 ? NONE32 : rng_u32(r) % MAX_CONTAINERS, .open_device = rng_u32(r) % 2 ? NONE32 : rng_u32(r) % MAX_DEVICES,
                                       .cheats = { rng_u32(r) & 1, rng_u32(r) & 1, rng_u32(r) & 1, rng_u32(r) & 1 }, .stats = { rng_u32(r) % 1000, rng_u32(r) % 1000, rng_u32(r) % 1000, rng_u32(r) % 100000, rng_u32(r) % 100, rng_u32(r) % 100, some(r, 0, 1e6f) } }; break;
    case K_BOX: m->box_ = (own_box){ .index = rng_u32(r) % MAX_CONTAINERS, .slots = rng_u32(r) % (CONTAINER_SLOTS + 1) }; for (u32 i = 0; i < m->box_.slots; i++) if (rng_u32(r) % 2) { m->box_.mask |= 1u << i; m->box_.slot[i] = some_stack(r); } break;
    case K_PANEL: m->panel = (own_panel){ .index = rng_u32(r) % MAX_DEVICES, .stored = some(r, 0, 5000), .water_stored = some(r, 0, 500), .temperature = some(r, -20, 1500), .fuel = some(r, 0, 600), .satisfied = some(r, 0, 1), .progress = some(r, 0, 60), .timer = some(r, 0, 60) };
        for (int i = 0; i < QUEUE_LEN; i++) { m->panel.q[i].who = NOBODY; if (rng_u32(r) % 2) { m->panel.q[i].recipe = (u16)(rng_u32(r) % (u32)C.recipe_count); m->panel.q[i].count = (u16)(1 + rng_u32(r) % 20); m->panel.q[i].who = rng_u32(r) % 2 ? NOBODY : (u16)(rng_u32(r) % MAX_PLAYERS);
                                                                                  for (int k = 0; k < 6; k++) m->panel.q[i].inputs[k] = some_stack(r); } }
        break;
    case K_CMD:
        m->cmd = (sim_cmd){ .kind = (u8)(rng_u32(r) % (CMD_SLEEP + 1)), .a = rng_u32(r) >> (rng_u32(r) % 32), .b = rng_u32(r) >> (rng_u32(r) % 32), .n = rng_u32(r) >> (rng_u32(r) % 32) };
        if (rng_u32(r) & 1) { m->cmd.pos = somewhere(r); m->cmd.yaw = some(r, -3, 3); }
        if (rng_u32(r) & 1) for (int i = 0; i < 6; i++) m->cmd.slots[i] = (u16)rng_u32(r);
        break;
    default:
        m->event = (sim_event){ .kind = (u8)(rng_u32(r) % EV_COUNT), .id = (u16)rng_u32(r), .index = rng_u32(r) >> (rng_u32(r) % 32), .pos = somewhere(r), .value = rng_u32(r) % 3 ? some(r, -100, 100) : 0, .who = rng_u32(r) % 4 ? (u16)(rng_u32(r) % MAX_PLAYERS) : NOBODY };
        if (rng_u32(r) % 3 == 0) m->event.index = NONE32;
        if (rng_u32(r) & 1) m->event.pos2 = somewhere(r);
        if (rng_u32(r) & 1) snprintf(m->event.text, sizeof m->event.text, "%s", rng_u32(r) & 1 ? "Ada was killed by a wolf" : "ü");
        break;
    }
}

/* Writes m; returns the length, 0 when the writer refused */
static size_t put(int kind, any *m, u8 *buf, size_t cap) {
    bitio b = bits_writer(buf, cap);
    memset(buf, 0, cap);
    code(&b, kind, m, 0);
    return b.bad ? 0 : bits_size(&b);
}
static int get(int kind, any *m, const u8 *buf, size_t len, const content *c) {
    bitio b = bits_reader(buf, len);
    memset(m, 0, sizeof *m);
    code(&b, kind, m, c);
    return !b.bad;
}

static void test_round_trip(void) {
    rng r = rng_seed(1);
    for (int kind = 0; kind < KINDS; kind++) {
        size_t longest = 0;
        for (int n = 0; n < 3000; n++) {
            any m, back, again;
            static u8 a[8192], b[8192], c[8192];
            make(&r, kind, &m);
            const size_t la = put(kind, &m, a, sizeof a);
            CHECK(la > 0, "%s is not written", kind_names[kind]);
            if (!la) break;
            longest = la > longest ? la : longest;
            CHECK(get(kind, &back, a, la, &C), "%s is not read back", kind_names[kind]);
            /* What came out is what a second trip gives too: reading settles every value on the wire's grid */
            const size_t lb = put(kind, &back, b, sizeof b);
            CHECK(lb == la && !memcmp(a, b, la), "%s changes on its second trip (%zu, %zu bytes)", kind_names[kind], la, lb);
            CHECK(get(kind, &again, b, lb, &C) && put(kind, &again, c, sizeof c) == lb && !memcmp(b, c, lb), "%s", kind_names[kind]);
            /* Cut short anywhere, it is refused */
            for (size_t cut = 0; cut < la; cut += 1 + la / 16) CHECK(!get(kind, &again, a, cut, &C), "%s cut to %zu of %zu bytes is accepted", kind_names[kind], cut, la);
            if (g_fails) return;
        }
        if (getenv("PROTO_SIZES")) printf("  %-9s at most %zu bytes\n", kind_names[kind], longest);
    }
}

/* The values themselves, where exactness matters */
static void test_values(void) {
    rng r = rng_seed(2);
    static u8 buf[8192];
    any m, back;
    for (int n = 0; n < 2000; n++) {
        /* Positions of others: 8 mm sideways, 16 mm in height */
        make(&r, K_PLAYER, &m);
        get(K_PLAYER, &back, buf, put(K_PLAYER, &m, buf, sizeof buf), &C);
        CHECK(fabsf(back.actor.pos.x - m.actor.pos.x) < 0.005f && fabsf(back.actor.pos.y - m.actor.pos.y) < 0.009f && fabsf(back.actor.pos.z - m.actor.pos.z) < 0.005f);
        CHECK(fabsf(remainderf(back.actor.yaw - m.actor.yaw, 2 * PI_F)) < 0.002f && fabsf(back.actor.pitch - m.actor.pitch) < 0.004f);
        CHECK(back.actor.def == m.actor.def && !memcmp(back.actor.worn, m.actor.worn, sizeof m.actor.worn) && back.actor.flags == m.actor.flags && back.actor.anim == m.actor.anim && back.actor.draw == m.actor.draw && back.actor.empty == m.actor.empty);
        /* The own body: bit for bit, the prediction replays on it */
        make(&r, K_SELF, &m);
        get(K_SELF, &back, buf, put(K_SELF, &m, buf, sizeof buf), &C);
        CHECK(!memcmp(&back.self.pos, &m.self.pos, sizeof(vec3)) && !memcmp(&back.self.vel, &m.self.vel, sizeof(vec3)) && back.self.stamina == m.self.stamina && back.self.hotbar == m.self.hotbar);
        /* Inputs: what proto_input_snap makes of them is what arrives, and snapping twice changes nothing */
        make(&r, K_INPUT, &m);
        for (u32 i = 0; i < m.input.count; i++) proto_input_snap(&m.input.in[i]);
        get(K_INPUT, &back, buf, put(K_INPUT, &m, buf, sizeof buf), &C);
        CHECK(back.input.seq == m.input.seq && back.input.view == m.input.view && back.input.count == m.input.count);
        for (u32 i = 0; i < m.input.count; i++) {
            sim_input twice = m.input.in[i];
            proto_input_snap(&twice);
            CHECK(!memcmp(&back.input.in[i], &m.input.in[i], sizeof(sim_input)) && !memcmp(&twice, &m.input.in[i], sizeof twice), "input %u of %u", i, m.input.count);
            CHECK(!sim_input_clean(&twice), "a snapped input is a clean one");
        }
        make(&r, K_CMD, &m);
        get(K_CMD, &back, buf, put(K_CMD, &m, buf, sizeof buf), &C);
        CHECK(back.cmd.kind == m.cmd.kind && back.cmd.a == m.cmd.a && back.cmd.b == m.cmd.b && back.cmd.n == m.cmd.n && !memcmp(back.cmd.slots, m.cmd.slots, sizeof m.cmd.slots) &&
              !memcmp(&back.cmd.pos, &m.cmd.pos, sizeof(vec3)) && back.cmd.yaw == m.cmd.yaw);
        make(&r, K_EVENT, &m);
        get(K_EVENT, &back, buf, put(K_EVENT, &m, buf, sizeof buf), &C);
        CHECK(back.event.kind == m.event.kind && back.event.id == m.event.id && back.event.index == m.event.index && back.event.who == m.event.who && back.event.value == m.event.value &&
              !strcmp(back.event.text, m.event.text) && v3_dist(back.event.pos2, m.event.pos2) < 0.02f && v3_dist(back.event.pos, m.event.pos) < 0.02f);
        if (g_fails) return;
    }
    /* Standing still and full speed are exact */
    sim_input in = { .move_x = 0, .move_z = 1 };
    proto_input_snap(&in);
    CHECK(in.move_x == 0 && in.move_z == 1);
    in = (sim_input){ .move_x = -1, .move_z = 0.5f, .yaw = NAN, .pitch = INFINITY };
    proto_input_snap(&in);
    CHECK(in.move_x == -1 && fabsf(in.move_z - 0.5f) < 0.005f && in.yaw == 0 && isfinite(in.pitch));
    /* Things that are not in the game are refused where the reader has the tables */
    memset(&m, 0, sizeof m);
    for (int i = 0; i < WEAR_COUNT; i++) m.actor.worn[i] = NONE16;
    m.actor.def = (u16)C.item_count;
    size_t len = put(K_PLAYER, &m, buf, sizeof buf);
    CHECK(len && !get(K_PLAYER, &back, buf, len, &C) && get(K_PLAYER, &back, buf, len, 0), "an item that does not exist");
    m.actor.def = (u16)C.creature_count;
    len = put(K_CREATURE, &m, buf, sizeof buf);
    CHECK(len && !get(K_CREATURE, &back, buf, len, &C), "a creature that does not exist");
    memset(&m, 0, sizeof m);
    m.thing = (net_thing){ .index = 5, .used = 1, .piece = { .def = (u16)C.piece_count, .used = 1, .device = NONE16, .owner = NOBODY } };
    len = put(K_THING + TK_PIECE, &m, buf, sizeof buf);
    CHECK(len && !get(K_THING + TK_PIECE, &back, buf, len, &C), "a piece that does not exist");
    memset(&m, 0, sizeof m);
    m.stack = stack_make(&C, 3, 1, 50); m.stack.item = (u16)C.item_count;
    len = put(K_STACK, &m, buf, sizeof buf);
    CHECK(len && !get(K_STACK, &back, buf, len, &C), "a stack of an item that does not exist");
    /* What is one's own arrives as it is: stacks with all their parts, and the things from outside */
    rng r2 = rng_seed(9);
    for (int n = 0; n < 2000; n++) {
        make(&r2, K_STACK, &m);
        get(K_STACK, &back, buf, put(K_STACK, &m, buf, sizeof buf), &C);
        CHECK(stack_empty(&m.stack) ? stack_empty(&back.stack) : back.stack.item == m.stack.item && back.stack.count == m.stack.count && back.stack.durability == m.stack.durability && back.stack.charge == m.stack.charge
              && back.stack.quality == m.stack.quality && back.stack.material == m.stack.material && back.stack.flags == m.stack.flags && !memcmp(back.stack.parts, m.stack.parts, sizeof m.stack.parts), "a stack");
        make(&r2, K_THING + TK_PIECE, &m);
        get(K_THING + TK_PIECE, &back, buf, put(K_THING + TK_PIECE, &m, buf, sizeof buf), &C);
        const piece *p = &m.thing.piece, *q = &back.thing.piece;
        CHECK(back.thing.index == m.thing.index && back.thing.used == m.thing.used && (!m.thing.used || (q->def == p->def && !memcmp(&q->pos, &p->pos, sizeof p->pos) && q->yaw == p->yaw && q->hp == p->hp
              && q->open == p->open && q->on == p->on && q->device == p->device && q->owner == p->owner && q->room_sides == p->room_sides && fabsf(q->stability - p->stability) < 0.003f)), "a piece: exact where bodies are made from it");
        make(&r2, K_SKILL, &m);
        get(K_SKILL, &back, buf, put(K_SKILL, &m, buf, sizeof buf), &C);
        for (int i = 0; i < SKILL_COUNT; i++) CHECK(fabsf(back.skill[i] - m.skill[i]) < 0.005f);
        if (g_fails) return;
    }
    /* Two builds of the game agree on what they are */
    u8 h1[32], h2[32];
    static content other;
    memcpy(&other, &C, sizeof other);
    proto_app_hash(&C, h1); proto_app_hash(&other, h2);
    CHECK(!memcmp(h1, h2, 32) && proto_content_hash(&C) == proto_content_hash(&other));
    other.items[3].stack_max++;
    proto_app_hash(&other, h2);
    CHECK(memcmp(h1, h2, 32) && proto_content_hash(&C) != proto_content_hash(&other), "one number changed in one item");
}

/* Noise and bent messages: no reader runs off, and what one accepts is something a writer writes */
static void test_fuzz(int rounds) {
    rng r = rng_seed(3);
    u64 accepted[KINDS] = { 0 };
    for (int n = 0; n < rounds; n++) {
        const int kind = (int)(rng_u32(&r) % KINDS);
        static u8 buf[8192], out[8192], out2[8192];
        any m, back, again;
        size_t len;
        if (rng_u32(&r) % 3 == 0) { len = rng_u32(&r) % 160; for (size_t i = 0; i < len; i++) buf[i] = (u8)rng_u32(&r); }
        else {
            make(&r, kind, &m);
            len = put(kind, &m, buf, sizeof buf);
            for (u32 k = 1 + rng_u32(&r) % 3; k > 0 && len; k--) {
                const u32 at = rng_u32(&r) % (u32)len;
                switch (rng_u32(&r) % 4) {
                case 0: buf[at] ^= (u8)(1u << rng_u32(&r) % 8); break;
                case 1: buf[at] = (u8)rng_u32(&r); break;
                case 2: memset(buf + at, rng_u32(&r) & 1 ? 0xff : 0, len - at); break;
                default: len = at; break;
                }
            }
        }
        u8 *const exact = malloc(len ? len : 1);       /* a block of its own: one byte too far is caught */
        memcpy(exact, buf, len);
        const int ok = get(kind, &back, exact, len, &C);
        free(exact);
        if (!ok) continue;
        accepted[kind]++;
        const size_t l1 = put(kind, &back, out, sizeof out);
        CHECK(l1 > 0, "%s: read something no writer writes", kind_names[kind]);
        if (!l1) continue;
        CHECK(get(kind, &again, out, l1, &C), "%s", kind_names[kind]);
        const size_t l2 = put(kind, &again, out2, sizeof out2);
        CHECK(l1 == l2 && !memcmp(out, out2, l1), "%s: accepted values do not settle", kind_names[kind]);
        /* Numbers that index something are in range */
        if (kind == K_ENTER) CHECK(back.enter.slot < MAX_PLAYERS && isfinite(back.enter.time));
        if (kind == K_ROSTER) CHECK(back.roster.slot < MAX_PLAYERS && memchr(back.roster.name, 0, sizeof back.roster.name));
        if (kind == K_HELLO) CHECK(memchr(back.hello.name, 0, sizeof back.hello.name) != 0);
        if (kind == K_CHAT) { CHECK(back.chat.from <= MAX_PLAYERS && back.chat.kind < CHAT_KINDS && memchr(back.chat.text, 0, sizeof back.chat.text)); for (const char *t = back.chat.text; *t; t++) CHECK((u8)*t >= 32 && *t != 127, "a control character in a line of talk"); }
        if (kind == K_INFO) CHECK(back.info.slots <= MAX_PLAYERS && memchr(back.info.name, 0, sizeof back.info.name) && memchr(back.info.note, 0, sizeof back.info.note));
        if (kind == K_PINGS) { CHECK(back.pings.count <= MAX_PLAYERS); for (u32 i = 0; i < back.pings.count; i++) CHECK(back.pings.slot[i] < MAX_PLAYERS); }
        if (kind == K_ADMIN) CHECK(memchr(back.admin.line, 0, sizeof back.admin.line) != 0);
        if (kind == K_INPUT) { CHECK(back.input.count >= 1 && back.input.count <= PROTO_REPEAT); for (u32 i = 0; i < back.input.count; i++) CHECK(!sim_input_clean(&back.input.in[i])); }
        if (kind == K_SELF) CHECK(isfinite(back.self.pos.x + back.self.pos.y + back.self.pos.z + back.self.vel.x + back.self.vel.y + back.self.vel.z + back.self.stamina) && back.self.hotbar < HOTBAR);
        if (kind == K_BODY) { CHECK(back.body.held == NONE16 || back.body.held < C.item_count); for (int i = 0; i < WEAR_COUNT; i++) CHECK(back.body.worn[i] == NONE16 || back.body.worn[i] < C.item_count); }
        if (kind == K_WORLD) CHECK(isfinite(back.world.time) && isfinite(back.world.weather.rain + back.world.weather.wind + back.world.weather.flood));
        if (kind == K_PLAYER) CHECK(back.actor.def == NONE16 || back.actor.def < C.item_count);
        if (kind == K_CREATURE) CHECK(back.actor.def < C.creature_count);
        if (kind == K_PLAYER || kind == K_CREATURE) CHECK(fabsf(back.actor.pos.x) <= WORLD_HALF && fabsf(back.actor.pos.z) <= WORLD_HALF && fabsf(back.actor.vel.y) <= 40);
        if (kind == K_STACK) CHECK(stack_empty(&back.stack) || (back.stack.item < C.item_count && (back.stack.material == 0xff || back.stack.material < C.material_count)));
        if (kind == K_THINGS) CHECK(back.things.kind < TK_COUNT && back.things.cell < THING_CELLS);
        if (kind >= K_THING && kind <= K_THING_LAST) {
            const net_thing *t = &back.thing;
            CHECK(t->index < proto_thing_limit(kind - K_THING));
            if (t->used && kind == K_THING + TK_PIECE) CHECK(t->piece.def < C.piece_count && isfinite(t->piece.pos.x + t->piece.yaw + t->piece.hp) && (t->piece.device == NONE16 || t->piece.device < MAX_DEVICES) && (t->piece.owner == NOBODY || t->piece.owner < MAX_PLAYERS));
            if (t->used && kind == K_THING + TK_DEVICE) CHECK(t->device.kind < DEVICE_COUNT && t->device.piece < MAX_PIECES && (t->device.container == NONE16 || t->device.container < MAX_CONTAINERS) && (t->device.target == NONE32 || t->device.target < MAX_CREATURES)
                                                              && (t->device.filter == NONE16 || t->device.filter < C.item_count));
            if (t->used && kind == K_THING + TK_LINK) CHECK(t->link.a < MAX_DEVICES && t->link.b < MAX_DEVICES && t->link.kind < 3);
            if (t->used && kind == K_THING + TK_BOX) CHECK(t->box.slots <= CONTAINER_SLOTS && t->box.kind < 3 && isfinite(t->box.pos.x) && (t->box.player == NOBODY || t->box.player < MAX_PLAYERS));
            if (t->used && kind == K_THING + TK_DROP) CHECK(!stack_empty(&t->drop.stack) && t->drop.stack.item < C.item_count && isfinite(t->drop.pos.x + t->drop.pos.y + t->drop.pos.z));
            if (t->used && kind == K_THING + TK_NODE) CHECK(isfinite(t->node.hp) && t->node.gone < 2);
        }
        if (kind == K_SHOTS) { CHECK(back.shots.count <= PROTO_SHOTS); for (u32 i = 0; i < back.shots.count; i++) { const net_shot *q = &back.shots.shot[i]; CHECK(q->index < MAX_PROJECTILES && q->kind <= PROJ_FIRE && (q->item == NONE16 || q->item < C.item_count)
                                                                                                                              && (q->owner == NOBODY || q->owner < MAX_PLAYERS) && isfinite(q->pos.x + q->pos.y + q->pos.z + q->vel.x + q->vel.y + q->vel.z)); } }
        if (kind == K_BAG) for (int i = 0; i < OWN_SLOTS; i++) CHECK(stack_empty(&back.bag.slot[i]) || back.bag.slot[i].item < C.item_count);
        if (kind == K_CRAFT) for (int i = 0; i < QUEUE_LEN; i++) CHECK(!back.craft.q[i].count || back.craft.q[i].recipe < C.recipe_count);
        if (kind == K_KNOW) for (int i = 0; i < MAX_RESEARCH; i++) CHECK(back.know.known[i] < 3);
        if (kind == K_SKILL) for (int i = 0; i < SKILL_COUNT; i++) CHECK(back.skill[i] >= 0 && back.skill[i] <= 100);
        if (kind == K_MISC) CHECK((back.misc.bed_piece == NONE32 || back.misc.bed_piece < MAX_PIECES) && (back.misc.open_container == NONE32 || back.misc.open_container < MAX_CONTAINERS) && (back.misc.open_device == NONE32 || back.misc.open_device < MAX_DEVICES) && isfinite(back.misc.stats.distance));
        if (kind == K_BOX) { CHECK(back.box_.index < MAX_CONTAINERS && back.box_.slots <= CONTAINER_SLOTS); for (u32 i = 0; i < CONTAINER_SLOTS; i++) CHECK(!(back.box_.mask >> i & 1) || i < back.box_.slots); }
        if (kind == K_PANEL) { CHECK(back.panel.index < MAX_DEVICES && isfinite(back.panel.stored + back.panel.fuel + back.panel.temperature + back.panel.progress)); for (int i = 0; i < QUEUE_LEN; i++) CHECK(!back.panel.q[i].count || (back.panel.q[i].recipe < C.recipe_count && (back.panel.q[i].who == NOBODY || back.panel.q[i].who < MAX_PLAYERS))); }
        if (kind == K_CMD) CHECK(back.cmd.kind <= CMD_SLEEP && isfinite(back.cmd.pos.x + back.cmd.pos.y + back.cmd.pos.z + back.cmd.yaw));
        if (kind == K_EVENT) CHECK(back.event.kind < EV_COUNT && memchr(back.event.text, 0, sizeof back.event.text) && isfinite(back.event.pos.x + back.event.value) && (back.event.who < MAX_PLAYERS || back.event.who == NOBODY));
        if (g_fails > 20) return;
    }
    for (int k = 0; k < KINDS; k++) CHECK(accepted[k] > 0, "no bent %s was ever accepted: the fuzzing does not reach its reader", kind_names[k]);
}

int main(int argc, char **argv) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    (void)world_flat; (void)put_player; (void)item_of; (void)piece_of; (void)tick; (void)order; (void)crowd; (void)now_ms;
    test_round_trip();
    test_values();
    test_fuzz(argc > 1 ? atoi(argv[1]) : 300000);
    if (g_fails) printf("%d failed\n", g_fails); else printf("online proto ok\n");
    return g_fails != 0;
}
