/* Rocks on slopes: on ten seeds of both maps and both ways to make them nothing that stands or lies in the wild shows its
 * lower edge, and what can be mined still shows enough of itself to be found. */
#include "sim/sim.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SEEDS = 10, WORKERS = 4 };
static atomic_int failures;
#define CHECK(c, ...) do { if (!(c)) { if (atomic_fetch_add(&failures, 1) < 40) { printf("%s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static content con;
typedef struct seen { int things, leaning; float worst, least; const char *worst_id, *least_id; } seen;

static void reach(const model_def *m, float *hx, float *hz, float *top) {
    *hx = *hz = *top = 0;
    for (int k = 0; k < m->box_count; k++) {
        const box *b = con.boxes + m->box_first + k;
        *hx = maxf(*hx, fabsf(b->center.x) + b->half.x); *hz = maxf(*hz, fabsf(b->center.z) + b->half.z); *top = maxf(*top, b->center.y + b->half.y);
    }
}
/* How far its lower edge comes out of the ground: the oval in its footprint, where the scans of stones end */
static float gap(const terrain *t, const prop *p, float hx, float hz) {
    const quat turn = prop_turn(p); float out = -1e9f;
    for (int i = 0; i < 32; i++) {
        const float a = (float)i * (PI_F / 16);
        const vec3 e = v3_add(p->pos, quat_rotate(turn, v3(sinf(a) * hx * 0.85f * p->scale, 0, cosf(a) * hz * 0.85f * p->scale)));
        out = maxf(out, e.y - terrain_height(t, e.x, e.z));
    }
    return out;
}
/* Which share of the round body in its box is above the ground */
static float shows(const terrain *t, const prop *p, float hx, float hz, float top) {
    const quat turn = prop_turn(p); int in = 0, above = 0;
    for (int y = 0; y < 8; y++) for (int z = -4; z <= 4; z++) for (int x = -4; x <= 4; x++) {
        if (x * x + z * z > 17) continue;
        const vec3 e = v3_add(p->pos, quat_rotate(turn, v3_mul(v3((float)x / 4 * hx, ((float)y + 0.5f) / 8 * top, (float)z / 4 * hz), p->scale)));
        in++; above += e.y > terrain_height(t, e.x, e.z);
    }
    return (float)above / (float)in;
}
static void look(const terrain *t, const prop *p, int mined, seen *s) {
    const model_def *m = con.models + p->model; float hx, hz, top; reach(m, &hx, &hz, &top);
    const float g = gap(t, p, hx, hz), v = shows(t, p, hx, hz, top);
    s->things++; s->leaning += p->up.y < 0.999f;
    if (g > s->worst) { s->worst = g; s->worst_id = m->id; }
    CHECK(g < 0.12f, "%s at %.0f %.0f hangs %.2f m in the air", m->id, p->pos.x, p->pos.z, g);
    if (mined && v < s->least) { s->least = v; s->least_id = m->id; }
    CHECK(!mined || v >= 0.4f, "only %.0f %% of %s at %.0f %.0f is to be seen, slope %.0f degrees, lean %.0f", v * 100, m->id, p->pos.x, p->pos.z,
          acosf(terrain_normal(t, p->pos.x, p->pos.z).y) * 57.3f, acosf(minf(p->up.y, 1)) * 57.3f);
}

/* One world after another, shared out to a few threads */
static atomic_int next;
static seen all[MAP_COUNT * (WORLD_GEN + 1)];
static pthread_mutex_t adding = PTHREAD_MUTEX_INITIALIZER;
static void *worker(void *arg) {
    (void)arg;
    terrain *t = malloc(sizeof *t); world_layout *l = malloc(sizeof *l);
    if (!t || !l) { printf("out of memory\n"); exit(1); }
    for (int k; (k = atomic_fetch_add(&next, 1)) < SEEDS * (int)COUNT(all);) {
        const int kind = k % (int)COUNT(all);
        seen s = { .least = 1, .worst = -1e9f };
        terrain_generate(t, (u64)(k / (int)COUNT(all) + 1), kind / (WORLD_GEN + 1), kind % (WORLD_GEN + 1));
        world_populate(l, t, &con);
        for (int i = 0; i < l->node_count - l->cave_nodes; i++) {     /* not the ore in the caves: that is under the hill, where it belongs */
            const node_spawn *n = l->nodes + i; const node_def *d = con.nodes + n->type;
            if (!con.models[d->model].box_count) continue;
            look(t, &(prop){ .pos = n->pos, .yaw = n->yaw, .scale = n->scale, .model = d->model, .up = node_up(t, n, &con) }, d->tool == TOOL_MINE, &s);
        }
        for (int i = 0; i < l->prop_count; i++) {
            const char *id = con.models[l->props[i].model].id;
            if (!strcmp(id, "boulder") || !strncmp(id, "outcrop", 7)) look(t, l->props + i, 0, &s);
        }
        pthread_mutex_lock(&adding);
        seen *a = all + kind; a->things += s.things; a->leaning += s.leaning;
        if (!a->worst_id || s.worst > a->worst) { a->worst = s.worst; a->worst_id = s.worst_id; }
        if (!a->least_id || s.least < a->least) { a->least = s.least; a->least_id = s.least_id; }
        pthread_mutex_unlock(&adding);
    }
    free(t); free(l);
    return 0;
}

int main(void) {
    if (content_load(&con, "common/data")) { printf("content: %s\n", con.error); return 1; }
    pthread_t threads[WORKERS]; int started[WORKERS] = { 0 };
    for (int i = 1; i < WORKERS; i++) started[i] = !pthread_create(&threads[i], 0, worker, 0);
    worker(0);
    for (int i = 1; i < WORKERS; i++) if (started[i]) pthread_join(threads[i], 0);
    for (int k = 0; k < (int)COUNT(all); k++) {
        const seen *s = all + k;
        printf("%s, made in way %d: %d things, %d lean; the highest edge is %.2f m out (%s), the least of an ore to be seen %.0f %% (%s)\n",
               map_names[k / (WORLD_GEN + 1)], k % (WORLD_GEN + 1), s->things, s->leaning, s->worst, s->worst_id, s->least * 100, s->least_id);
        CHECK(s->things > 100000 && s->leaning > 5000, "nothing to look at");
    }
    printf("test_rocks: %d failures\n", atomic_load(&failures));
    return atomic_load(&failures) != 0;
}
