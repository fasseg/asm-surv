#include "app/links.h"
#include "app/app.h"
#include "app/xform.h"

enum { MAX_STRANDS = 1024, PARTS = 72, POINTS = 72, FLOORS = 128, NEW_PER_FRAME = 16, SCAN = 4096,
       MAX_RUNNERS = 32, MARKS = 14, MAX_GOODS = 192, NONE_LEFT = 0xffff };
#define CABLE_LIES 0.05f                                    /* middle of what lies there above the ground */
#define PIPE_LIES 0.07f
#define BELT_SPEED 0.9f
#define MARK_GAP 0.2f                                       /* as painted on the conveyor's belt */
#define GOODS_SIZE 0.3f

/* --- models --- */
enum { M_CABLE, M_PIPE = 3, M_TRACK = 8, M_ELBOW = 11, M_LEG, M_BAND, M_CHEVRON, M_CRATE, M_COUNT };
static const char *const model_names[M_COUNT] = { "link_cable_short", "link_cable_half", "link_cable_long", "link_pipe_short", "link_pipe_half", "link_pipe_long",
    "link_pipe_third", "link_pipe_most", "link_track_short", "link_track_half", "link_track_long", "link_elbow", "link_leg", "link_band", "link_chevron", "chest_wood" };
static const float lengths[5] = { 0.3f, 0.6f, 1.2f, 0.42f, 0.85f };           /* the last two for pipes only */
static int models[M_COUNT], ready;

/* --- one link as it is laid --- */
typedef struct side { u32 piece; u16 def; vec3 pos; float yaw; } side;
typedef struct strand {
    link of; u16 index;
    side a, b;                                              /* as they stood when it was laid */
    u8 parts, points;
    float length;
    vec3 mid; float reach;
    vec3 point[POINTS]; vis part[PARTS];
    u8 in_grass[POINTS];                                    /* a cable that lies there */
} strand;
static strand strands[MAX_STRANDS];
static int strand_top;
static u16 strand_of[MAX_LINKS];                            /* + 1 */
static int scan, fresh = 1;

/* --- goods on their way, and the belts that run --- */
typedef struct runner { u8 used, seen; u16 device; float phase, wait; u32 turn; u16 last; vis band, mark[MARKS]; } runner;
typedef struct goods { u8 used; u16 device, in, out; float s; float low, size; int upright; vis v; } goods;      /* in, out: strands */
static runner runners[MAX_RUNNERS];
static goods moving[MAX_GOODS];

/* How far away they are left out, by the quality's view distance: 50, 84, 132, 160 m */
static float strands_far(void) { return clampf(set.view_distance * 0.12f, 40, 160); }
static float goods_far(void) { return strands_far() * 0.5f; }

static int is_mover(const device *d) { return d->kind == DEVICE_CONVEYOR || d->kind == DEVICE_SORTER; }
static vec3 to_local(const side *d, vec3 p) { return yaw_rotate(v3_sub(p, d->pos), -d->yaw); }
static vec3 to_world(const side *d, vec3 p) { return v3_add(d->pos, yaw_rotate(p, d->yaw)); }

static int side_of(const sim *s, u16 dev, side *out) {
    if (dev >= s->device_top || !s->devices[dev].used) return 0;
    const u32 k = s->devices[dev].piece;
    if (k >= (u32)s->piece_top || !s->pieces[k].used || s->pieces[k].def == NONE16) return 0;
    const piece *p = &s->pieces[k];
    *out = (side){ k, p->def, p->pos, p->yaw };
    return 1;
}
static int side_same(const side *a, const side *b) {
    return a->piece == b->piece && a->def == b->def && a->pos.x == b->pos.x && a->pos.y == b->pos.y && a->pos.z == b->pos.z && a->yaw == b->yaw;
}

static void strand_free(int n) {
    strand *t = &strands[n];
    for (int i = 0; i < t->parts; i++) vis_free(&t->part[i]);
    strand_of[t->index] = 0;
    t->of.used = 0;
    t->parts = t->points = 0;
    for (int i = 0; i < MAX_GOODS; i++) if (moving[i].used && (moving[i].in == n || moving[i].out == n)) { vis_free(&moving[i].v); moving[i].used = 0; }
    while (strand_top && !strands[strand_top - 1].of.used) strand_top--;
}

/* --- where it runs --- */

/* What one walks on near a link. Walls and furniture do not count: a pipe goes through them, not over */
static struct { box b; vec3 pos; float yaw; } floors[FLOORS];
static int floor_count;
static void floors_find(const sim *s, vec3 mid, float reach) {
    static u32 found[2048];
    floor_count = 0;
    const int n = phys_sphere(s->phys, mid, reach, BODY_BIT(BODY_PIECE), found, COUNT(found));
    for (int i = 0; i < n; i++) {
        const phys_body *b = phys_get(s->phys, found[i]);
        if (!b || b->owner >= (u32)s->piece_top || !s->pieces[b->owner].used) continue;
        const int shape = s->c->pieces[s->pieces[b->owner].def].shape;
        if (shape != SHAPE_FOUNDATION && shape != SHAPE_FLOOR && shape != SHAPE_STAIRS) continue;
        for (int k = 0; k < b->box_count && floor_count < FLOORS; k++) { floors[floor_count].b = b->boxes[k]; floors[floor_count].pos = b->pos; floors[floor_count++].yaw = b->yaw; }
    }
}
static float ground_at(const sim *s, float x, float z, float top) {
    float y = terrain_height(s->ground, x, z);
    for (int i = 0; i < floor_count; i++) {
        const box *b = &floors[i].b;
        const float h = floors[i].pos.y + b->center.y + b->half.y;
        if (h <= y || h > top) continue;
        const vec3 l = v3_sub(yaw_rotate(v3_sub(v3(x, 0, z), v3(floors[i].pos.x, 0, floors[i].pos.z)), -floors[i].yaw), b->center);
        if (fabsf(l.x) <= b->half.x && fabsf(l.z) <= b->half.z) y = h;
    }
    return y;
}

/* Where a line towards `to` leaves the device's body, `in` metres further inside */
static vec3 edge_of(const sim *s, const side *d, vec3 to, float in) {
    const model_def *m = &s->c->models[s->c->pieces[d->def].model];
    if (!m->box_count) return d->pos;
    const box *b = &s->c->boxes[m->box_first];
    const vec3 l = v3_sub(to_local(d, to), b->center);
    const float flat = hypotf(l.x, l.z);
    if (flat < 1e-3f) return d->pos;
    const float x = l.x / flat, z = l.z / flat;
    const float t = minf(minf(b->half.x / maxf(fabsf(x), 1e-3f), b->half.z / maxf(fabsf(z), 1e-3f)), maxf(b->half.x, b->half.z));    /* a tank is round */
    return to_world(d, v3(b->center.x + x * maxf(t - in, 0), 0, b->center.z + z * maxf(t - in, 0)));
}
/* Where a cable is plugged in: on the side it comes from, or at the post of what stands on one */
static vec3 socket_of(const sim *s, const side *d, vec3 to) {
    const piece_def *p = &s->c->pieces[d->def];
    const float h = s->c->models[p->model].height;
    if (p->device == DEVICE_WIND) return to_world(d, v3(0, 1, 0));
    if (p->device == DEVICE_SOLAR) return to_world(d, v3(0, 0.5f, -0.4f));
    if (p->device == DEVICE_LIGHT && h > 1) return to_world(d, v3(0, 0.74f, 0));
    if (h < 0.5f) return to_world(d, v3(0, h * 0.5f, 0));
    vec3 at = edge_of(s, d, to, 0.06f);
    at.y += minf(h * 0.55f, 1);
    return at;
}

static float mover_half(const device *d) { return d->kind == DEVICE_CONVEYOR ? 1.5f : 0.5f; }
static float mover_top(const device *d) { return d->kind == DEVICE_CONVEYOR ? 0.67f : 0.46f; }
/* Goods get on at the +z end of a conveyor and off at the other. From there round its corner towards `to`, never through it */
static int ways_round(const side *d, const device *dev, float end, vec3 to, vec3 *out) {
    const float half = mover_half(dev), aside = 0.85f, top = mover_top(dev);
    const vec3 l = to_local(d, to);
    int n = 0;
    out[n++] = to_world(d, v3(0, top, end * half));
    if (l.z * end > half + 0.1f) return n;
    const float x = l.x < 0 ? -aside : aside;
    out[n++] = to_world(d, v3(x, top, end * (half + 0.35f)));
    if (l.z * end < -half && fabsf(l.x) < aside) out[n++] = to_world(d, v3(x, top, -end * (half + 0.1f)));
    return n;
}

static void add_part(strand *t, int model, vec3 pos, quat q, float scale) {
    if (t->parts >= PARTS || models[model] < 0) return;
    const u16 m = g_assets.model_of[models[model]];
    if (m == NONE16) return;
    const vis v = vis_create(m, pos, q, scale, TINT_DEFAULT);
    if (v.count) t->part[t->parts++] = v;
}
static quat along(vec3 dir) {                                  /* z along it, upright */
    vec3 x = v3_cross(v3(0, 1, 0), dir);
    if (v3_dot(x, x) < 1e-5f) x = v3(1, 0, 0);
    x = v3_norm(x);
    return from_axes(x, v3_cross(dir, x), dir);
}
/* Fills a straight run with pieces of the length that fits best: they only scale as a whole, a stretched one is thicker */
static void add_run(strand *t, int kind, vec3 a, vec3 b) {
    const float d = v3_dist(a, b);
    if (d < 0.03f) return;
    int best = 0, count = 1;
    float least = 1e9f;
    for (int k = 0; k < (kind == M_PIPE ? 5 : 3); k++) {
        const int n = maxi(1, (int)lroundf(d / lengths[k]));
        const float cost = fabsf(logf(d / ((float)n * lengths[k]))) + 0.05f * (float)n;
        if (cost < least) { least = cost; best = k; count = n; }
    }
    const quat q = along(v3_mul(v3_sub(b, a), 1 / d));
    for (int i = 0; i < count; i++) add_part(t, kind + best, v3_lerp(a, b, ((float)i + 0.5f) / (float)count), q, d / ((float)count * lengths[best]));
}
static void add_point(strand *t, vec3 p) { if (t->points < POINTS) t->point[t->points++] = p; }

static void lay_cable(const sim *s, strand *t, float top) {
    enum { STEPS = 96 };
    const vec3 a = socket_of(s, &t->a, t->b.pos), b = socket_of(s, &t->b, t->a.pos);
    const float flat = hypotf(b.x - a.x, b.z - a.z), sag = 0.07f * flat, way = (float)(hash_u32(t->index + 7u) % 628) * 0.01f;
    const vec3 aside = flat > 0.01f ? v3((b.z - a.z) / flat, 0, (a.x - b.x) / flat) : v3(0, 0, 0);
    vec3 at[STEPS + 1]; float run[STEPS + 1];
    const int n = clampi((int)(flat * 4), 8, STEPS);
    for (int i = 0; i <= n; i++) {
        const float k = (float)i / (float)n;
        vec3 p = v3_lerp(a, b, k);
        p.y -= 4 * sag * k * (1 - k);
        const float low = ground_at(s, p.x, p.z, top) + CABLE_LIES, under = smoothf(0, 0.2f, low - p.y);
        p = v3_mad(p, aside, under * sinf(PI_F * k) * minf(0.3f, flat * 0.03f) * sinf(k * flat * 0.9f + way));      /* what lies there is not straight */
        if (i && i < n) p.y = maxf(p.y, low);
        at[i] = p;
        run[i] = i ? run[i - 1] + v3_dist(at[i - 1], p) : 0;
    }
    /* Pieces of one length, so that it is as thick everywhere. A short one is looked at from close by */
    const int count = clampi((int)lroundf(run[n] / (run[n] < 7 ? 0.6f : 1.2f)), 1, POINTS - 1);
    int k = 0;
    for (int i = 0; i <= count; i++) {
        const float want = run[n] * (float)i / (float)count;
        while (k < n - 1 && run[k + 1] < want) k++;
        add_point(t, v3_lerp(at[k], at[k + 1], clampf((want - run[k]) / maxf(run[k + 1] - run[k], 1e-4f), 0, 1)));
    }
    for (int i = 0; i < t->points; i++) t->in_grass[i] = t->point[i].y - terrain_height(s->ground, t->point[i].x, t->point[i].z) < 0.3f;
    for (int i = 1; i < t->points; i++) add_run(t, M_CABLE, t->point[i - 1], t->point[i]);
}

static void lay_pipe(const sim *s, strand *t, float top) {
    enum { STEPS = 128 };
    const vec3 a = edge_of(s, &t->a, t->b.pos, 0.25f), b = edge_of(s, &t->b, t->a.pos, 0.25f);
    const float flat = hypotf(b.x - a.x, b.z - a.z);
    vec3 at[2 * STEPS + 4];
    int n = 0;
    const int steps = clampi((int)(flat / 0.25f), 1, STEPS);
    for (int i = 0; i <= steps; i++) {
        vec3 p = v3_lerp(a, b, (float)i / (float)steps);
        p.y = ground_at(s, p.x, p.z, top) + PIPE_LIES;
        /* Up or down the edge of a floor */
        if (n && fabsf(p.y - at[n - 1].y) > 0.25f) { const vec3 last = at[n - 1]; at[n++] = p.y > last.y ? v3(last.x, p.y, last.z) : v3(p.x, last.y, p.z); }
        at[n++] = p;
    }
    /* As few straight pieces as follow the ground closely */
    add_point(t, at[0]);
    for (int i = 0; i < n - 1;) {
        int to = i + 1;
        for (int j = i + 2; j < n; j++) {
            const float d = hypotf(at[j].x - at[i].x, at[j].z - at[i].z);
            int fits = d > 0.05f;
            for (int k = i + 1; k < j && fits; k++) {
                const float over = lerpf(at[i].y, at[j].y, hypotf(at[k].x - at[i].x, at[k].z - at[i].z) / d) - at[k].y;
                fits = over > -0.03f && over < 0.07f;
            }
            if (!fits) break;
            to = j;
        }
        if (t->points == POINTS - 1) to = n - 1;
        add_point(t, at[to]);
        i = to;
    }
    for (int i = 1; i < t->points; i++) {
        add_run(t, M_PIPE, t->point[i - 1], t->point[i]);
        if (i + 1 < t->points && v3_dot(v3_norm(v3_sub(t->point[i], t->point[i - 1])), v3_norm(v3_sub(t->point[i + 1], t->point[i]))) < 0.95f) add_part(t, M_ELBOW, t->point[i], NO_TURN, 1);
    }
}

/* From the box down to the belt or back up, on legs. Next to each other they need none */
static void lay_track(const sim *s, strand *t, float top) {
    const device *da = &s->devices[t->of.a], *db = &s->devices[t->of.b];
    vec3 from[3], to[3];
    int n = 0, m = 0;
    if (is_mover(da)) n = ways_round(&t->a, da, -1, t->b.pos, from);
    if (is_mover(db)) m = ways_round(&t->b, db, 1, n ? from[n - 1] : t->a.pos, to);
    if (!n) { from[0] = edge_of(s, &t->a, m ? to[m - 1] : t->b.pos, 0.12f); from[0].y += minf(s->c->models[s->c->pieces[t->a.def].model].height * 0.75f, 0.62f); n = 1; }
    if (!m) { to[0] = edge_of(s, &t->b, from[n - 1], 0.12f); to[0].y += minf(s->c->models[s->c->pieces[t->b.def].model].height * 0.75f, 0.62f); m = 1; }
    for (int i = 0; i < n; i++) add_point(t, from[i]);
    for (int i = m - 1; i >= 0; i--) add_point(t, to[i]);
    float left = 0.6f;
    for (int i = 1; i < t->points; i++) {
        const vec3 a = t->point[i - 1], b = t->point[i];
        const float d = v3_dist(a, b);
        if (t->points == 2 && d < 0.45f) break;
        add_run(t, M_TRACK, a, b);
        const quat q = quat_yaw(atan2f(b.x - a.x, b.z - a.z));
        for (; left < d; left += 2.2f) {
            const vec3 p = v3_lerp(a, b, left / d);
            const float foot = ground_at(s, p.x, p.z, top), high = p.y - 0.05f - foot;
            const int count = maxi(1, (int)lroundf(high / 0.5f));
            for (int k = 0; k < count && high > 0.12f; k++) add_part(t, M_LEG, v3(p.x, foot + high * (float)k / (float)count, p.z), q, high / ((float)count * 0.5f));
        }
        left -= d;
    }
}

static int strand_make(const sim *s, u32 index, const side *a, const side *b) {
    int n = 0;
    while (n < strand_top && strands[n].of.used) n++;
    if (n >= MAX_STRANDS) return 0;
    strand *t = &strands[n];
    *t = (strand){ .of = s->links[index], .index = (u16)index, .a = *a, .b = *b, .mid = v3_lerp(a->pos, b->pos, 0.5f), .reach = v3_dist(a->pos, b->pos) * 0.5f };
    strand_top = maxi(strand_top, n + 1);
    strand_of[index] = (u16)(n + 1);
    const float top = maxf(a->pos.y, b->pos.y) + 0.3f;
    const vec3 way = v3_sub(b->pos, a->pos), ea = edge_of(s, a, b->pos, 0), eb = edge_of(s, b, a->pos, 0);
    /* Wall to wall there is nothing in between, but goods still go over */
    if (t->of.kind != LINK_ITEM && (eb.x - ea.x) * way.x + (eb.z - ea.z) * way.z <= 0.02f && fabsf(way.y) < 1) return 1;
    floors_find(s, t->mid, t->reach + 1);
    if (t->of.kind == LINK_POWER) lay_cable(s, t, top);
    else if (t->of.kind == LINK_WATER) lay_pipe(s, t, top);
    else lay_track(s, t, top);
    for (int i = 1; i < t->points; i++) t->length += v3_dist(t->point[i - 1], t->point[i]);
    return 1;
}

static float gap_to(const strand *t) {                         /* from the eye to the nearest of it */
    const vec3 way = v3_sub(t->b.pos, t->a.pos);
    const float k = clampf(v3_dot(v3_sub(g.eye, t->a.pos), way) / maxf(v3_dot(way, way), 1e-4f), 0, 1);
    return v3_dist(v3_mad(t->a.pos, way, k), g.eye);
}

/* --- goods --- */

static vec3 on_path(const vec3 *p, int n, float s, vec3 *dir) {
    for (int i = 1; i < n; i++) {
        const float d = v3_dist(p[i - 1], p[i]);
        if (s > d && i < n - 1) { s -= d; continue; }
        *dir = v3_norm(v3_sub(p[i], p[i - 1]));
        return v3_lerp(p[i - 1], p[i], clampf(s / maxf(d, 1e-4f), 0, 1));
    }
    return p[0];
}

/* What a stack of the box is, another one each time. NONE16: empty, or online and never looked into */
static u16 one_of(const sim *s, const device *d, u32 turn) {
    if (d->container >= s->container_top || !s->containers[d->container].used) return NONE16;
    const container *k = &s->containers[d->container];
    u16 full[CONTAINER_SLOTS]; u32 n = 0;
    for (int i = 0; i < k->slots && i < CONTAINER_SLOTS; i++) if (!stack_empty(&k->slot[i]) && k->slot[i].item < s->c->item_count) full[n++] = k->slot[i].item;
    return n ? full[turn % n] : NONE16;
}

static void goods_start(const sim *s, runner *r) {
    int in = -1, out = -1, ins = 0, outs = 0, slot = 0;
    for (int pass = 0; pass < 2; pass++) {
        const int want_in = ins ? (int)(r->turn % (u32)ins) : 0, want_out = outs ? (int)(r->turn % (u32)outs) : 0;
        int i = 0, o = 0;
        for (int n = 0; n < strand_top; n++) {
            const strand *t = &strands[n];
            if (!t->of.used || t->of.kind != LINK_ITEM || !t->points) continue;
            if (t->of.b == r->device && !is_mover(&s->devices[t->of.a])) { if (pass && i == want_in) in = n; i++; }
            if (t->of.a == r->device) { if (pass && o == want_out) out = n; o++; }
        }
        ins = i; outs = o;
    }
    if (out < 0) return;
    while (slot < MAX_GOODS && moving[slot].used) slot++;
    if (slot == MAX_GOODS) return;
    const device *d = &s->devices[r->device];
    u16 item = d->filter < s->c->item_count ? d->filter : one_of(s, d, r->turn);
    if (item == NONE16 && in >= 0) item = one_of(s, &s->devices[strands[in].of.a], r->turn);
    if (item == NONE16) item = r->last;
    r->last = item;
    /* Online only the owner of an open box knows what is in it: a small crate stands for the rest */
    const int content_model = item < s->c->item_count ? s->c->items[item].model : models[M_CRATE];
    const u16 m = content_model >= 0 && content_model < MAX_MODELS ? g_assets.model_of[content_model] : NONE16;
    if (m == NONE16) return;
    const pak_model *k = &g_assets.models[m];
    const vec3 size = v3(k->bounds_max[0] - k->bounds_min[0], k->bounds_max[1] - k->bounds_min[1], k->bounds_max[2] - k->bounds_min[2]);
    const int upright = size.y <= 1.2f * maxf(size.x, size.z);
    moving[slot] = (goods){ .used = 1, .device = r->device, .in = in < 0 ? NONE_LEFT : (u16)in, .out = (u16)out, .upright = upright, .low = upright ? k->bounds_min[1] : k->bounds_min[0],
        .size = minf(1, GOODS_SIZE / maxf(maxf(size.x, size.y), maxf(size.z, 0.01f))), .v = vis_create(m, v3(0, -1000, 0), NO_TURN, 0.01f, TINT_DEFAULT) };
    if (!moving[slot].v.count) moving[slot].used = 0;
}

static void goods_frame(const sim *s, float dt) {
    for (int i = 0; i < MAX_GOODS; i++) {
        goods *k = &moving[i];
        if (!k->used) continue;
        const strand *in = k->in == NONE_LEFT ? 0 : &strands[k->in], *out = &strands[k->out];
        const device *d = &s->devices[k->device];
        side at;
        k->s += dt * BELT_SPEED;
        const float half = mover_half(d), before = in ? in->length : 0, all = before + 2 * half + out->length;
        if (k->s >= all || !side_of(s, k->device, &at)) { vis_free(&k->v); k->used = 0; continue; }
        vec3 dir = v3(0, 0, 1), p;
        if (k->s < before) p = on_path(in->point, in->points, k->s, &dir);
        else if (k->s < before + 2 * half) { p = to_world(&at, v3(0, mover_top(d), half - (k->s - before))); dir = yaw_rotate(v3(0, 0, -1), at.yaw); }
        else p = on_path(out->point, out->points, k->s - before - 2 * half, &dir);
        if (v3_dot(v3_sub(p, g.eye), look_dir(g.eye_yaw, g.eye_pitch)) < -1.5f) continue;     /* behind the back */
        const float scale = k->size * maxf(smoothf(0, 0.2f, minf(k->s, all - k->s)), 0.02f);   /* out of the one box and into the other */
        const quat face = along(v3_mul(dir, -1));
        vis_move(&k->v, v3_add(p, quat_rotate(face, v3(0, -k->low * scale, 0))), k->upright ? face : quat_mul(face, quat_axis(v3(0, 0, 1), PI_F * 0.5f)), scale);
    }
}

static void runner_free(runner *r) {
    vis_free(&r->band);
    for (int i = 0; i < MARKS; i++) vis_free(&r->mark[i]);
    r->used = 0;
}
static runner *runner_of(u16 dev, int start) {
    runner *spare = 0;
    for (int i = 0; i < MAX_RUNNERS; i++) if (runners[i].used && runners[i].device == dev) return &runners[i]; else if (!runners[i].used && !spare) spare = &runners[i];
    if (!spare || !start) return 0;
    *spare = (runner){ .used = 1, .device = dev, .last = NONE16 };
    return spare;
}

static void runners_frame(const sim *s, float dt) {
    for (int i = 0; i < MAX_RUNNERS; i++) runners[i].seen = 0;
    const float far_ = goods_far();
    for (int n = 0; n < strand_top; n++) {
        const strand *t = &strands[n];
        if (!t->of.used || t->of.kind != LINK_ITEM || !is_mover(&s->devices[t->of.a]) || gap_to(t) > far_) continue;
        runner *const r = runner_of(t->of.a, s->devices[t->of.a].active);
        if (r) r->seen = 1;
    }
    for (int i = 0; i < MAX_RUNNERS; i++) {
        runner *r = &runners[i];
        if (!r->used) continue;
        const device *d = &s->devices[r->device];
        side at;
        if (!r->seen || !side_of(s, r->device, &at)) { runner_free(r); continue; }
        if (d->active && (r->wait -= dt) <= 0) {
            const float rate = s->c->pieces[at.def].item_rate;
            r->wait = 1 / maxf((rate > 0 ? rate : 1) * clampf(d->satisfied, 0.25f, 1), 0.1f);
            goods_start(s, r);
            r->turn++;
        }
        if (d->kind != DEVICE_CONVEYOR || models[M_BAND] < 0 || models[M_CHEVRON] < 0) { if (!d->active) runner_free(r); continue; }
        /* It stops where the painted marks are, then those are enough */
        const float before = r->phase;
        r->phase = fmodf(r->phase + dt * BELT_SPEED, MARK_GAP);
        int busy = d->active;
        for (int k = 0; k < MAX_GOODS && !busy; k++) busy = moving[k].used && moving[k].device == r->device;
        if (!busy && r->phase < before) { runner_free(r); continue; }
        if (!r->band.count) {
            r->band = vis_create_content(models[M_BAND], to_world(&at, v3(0, 0.668f, 0)), at.yaw, 1, TINT_DEFAULT);
            for (int k = 0; k < MARKS; k++) r->mark[k] = vis_create_content(models[M_CHEVRON], at.pos, at.yaw, 1, TINT_DEFAULT);
        }
        for (int k = 0; k < MARKS; k++) {
            float z = -1.35f + MARK_GAP * (float)k - r->phase;
            if (z < -1.4f) z += MARK_GAP * MARKS;
            vis_move(&r->mark[k], to_world(&at, v3(0, 0.672f, z)), quat_yaw(at.yaw), 1);
        }
    }
}

/* --- all of it --- */

void links_reset(void) {
    memset(strands, 0, sizeof strands); memset(strand_of, 0, sizeof strand_of); memset(runners, 0, sizeof runners); memset(moving, 0, sizeof moving);
    strand_top = scan = 0;
    fresh = 1;
}

void links_disturb(vec3 pos) {
    for (int n = 0; n < strand_top; n++) if (strands[n].of.used && v3_dist(strands[n].mid, pos) < strands[n].reach + 4) strand_free(n);
}

void links_frame(const sim *s, float dt) {
    if (!ready) { ready = 1; for (int i = 0; i < M_COUNT; i++) models[i] = content_find_model(s->c, model_names[i]); }
    const float far_ = strands_far();
    for (int n = 0; n < strand_top; n++) {                     /* cut, or one end is gone or another one: at once */
        const strand *t = &strands[n];
        if (!t->of.used) continue;
        const link *l = &s->links[t->index];
        side a, b;
        if (t->index >= s->link_top || !l->used || l->kind != t->of.kind || l->a != t->of.a || l->b != t->of.b || !side_of(s, l->a, &a) || !side_of(s, l->b, &b)
            || !side_same(&a, &t->a) || !side_same(&b, &t->b) || gap_to(t) > far_ + 5) strand_free(n);
    }
    int made = 0;
    for (int k = mini(s->link_top, fresh ? MAX_LINKS : SCAN); k > 0 && (fresh || made < NEW_PER_FRAME); k--) {
        if (scan >= s->link_top) scan = 0;
        const int i = scan++;
        const link *l = &s->links[i];
        side a, b;
        if (!l->used || strand_of[i] || !side_of(s, l->a, &a) || !side_of(s, l->b, &b)) continue;
        if (gap_to(&(const strand){ .a = a, .b = b }) < far_) made += strand_make(s, (u32)i, &a, &b);
    }
    fresh = 0;
    runners_frame(s, dt);
    goods_frame(s, dt);
}

void links_cover(u32 *cells) {
    for (int n = 0; n < strand_top; n++) {
        const strand *t = &strands[n];
        if (!t->of.used || gap_to(t) > 85) continue;
        for (int i = 1; i < t->points; i++) {
            if (t->of.kind == LINK_POWER && !t->in_grass[i - 1] && !t->in_grass[i]) continue;
            const vec3 a = t->point[i - 1], b = t->point[i];
            const int steps = 1 + (int)(v3_dist(a, b) / 0.3f);
            for (int k = 0; k <= steps; k++) {
                const vec3 p = v3_lerp(a, b, (float)k / (float)steps);
                const int x = (int)floorf(p.x / 0.75f), z = (int)floorf(p.z / 0.75f);
                cells[(z & 255) * 8 + (x & 255) / 32] |= 1u << (x & 31);
            }
        }
    }
}

static vec3 before_it(vec3 p) { const vec3 to = v3_sub(g.eye, p); const float d = v3_len(to); return v3_mad(p, to, minf(0.1f, d * 0.5f) / maxf(d, 1e-3f)); }
void links_show(const sim *s, int kind) {
    static const u32 colors[] = { 0xff30c8ff, 0xffffb040, 0xff60e080 };
    for (int i = 0; i < s->link_top; i++) {
        const link *l = &s->links[i];
        side a, b;
        if (!l->used || (kind >= 0 && l->kind != kind) || !side_of(s, l->a, &a) || !side_of(s, l->b, &b)) continue;
        vec3 straight[2] = { v3_add(a.pos, v3(0, 0.6f, 0)), v3_add(b.pos, v3(0, 0.6f, 0)) };
        const vec3 *p = straight;
        int n = 2;
        float length = v3_dist(straight[0], straight[1]);
        if (v3_dist(straight[0], g.eye) > 120) continue;
        if (strand_of[i] && strands[strand_of[i] - 1].points > 1) { const strand *t = &strands[strand_of[i] - 1]; p = t->point; n = t->points; length = t->length; }
        for (int k = 1; k < n; k++) scene_line(before_it(p[k - 1]), before_it(p[k]), colors[l->kind], 0.025f);
        if (l->kind != LINK_ITEM) continue;
        /* An arrow says which way goods go */
        vec3 dir = v3(0, 0, 1);
        const vec3 tip = before_it(on_path(p, n, fmodf(g.time * 1.5f, maxf(length, 0.1f)), &dir)), side_ = v3_mul(v3_norm(v3_cross(dir, v3_sub(g.eye, tip))), 0.09f);
        for (int k = -1; k <= 1; k += 2) scene_line(v3_add(v3_mad(tip, dir, -0.12f), v3_mul(side_, (float)k)), tip, 0xffffffff, 0.02f);
    }
}
