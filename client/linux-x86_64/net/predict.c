#include "net/predict.h"

#define FADE 0.86f                  /* per tick: a correction is down to a fifth after a sixth of a second */
#define NOTICE 0.01f                /* metres. Below that it is rounding */
#define JUMP 4.0f                   /* beyond this no fading: the server moved us (respawn, console) */

/* As the server does with what it receives: the numbers of the wire, then made sane */
static void run(sim *s, u32 me, const sim_input *sent) {
    sim_input in = *sent;
    player *const p = &s->players[me];
    /* What is open closes when the server says so: here its chest may not even be known yet */
    const u32 box_ = p->open_container, dev = p->open_device;
    sim_input_clean(&in);
    player_tick(s, me, &in);
    p->open_container = box_; p->open_device = dev;
}

void predict_step(predict *p, sim *s, u32 me, const sim_input *in) {
    player *const b = &s->players[me];
    if (p->started) b->body.pos = p->truth;
    p->started = 1;
    p->in[++p->seq % PREDICT_INPUTS] = *in;
    run(s, me, in);
    p->truth = b->body.pos;
    p->offset = v3_mul(p->offset, FADE);
    b->body.pos = v3_add(p->truth, p->offset);
    p->steps++;
}

void predict_correct(predict *p, sim *s, u32 me, const proto_self *self, u32 ack) {
    player *const b = &s->players[me];
    const vec3 before = p->truth;
    const int first = !p->started;
    b->body = (capsule_state){ .pos = self->pos, .vel = self->vel, .grounded = self->grounded, .ground_normal = self->ground_normal, .ground_body = PHYS_NONE };
    b->life.stamina = self->stamina; b->fall_speed = self->fall_speed;
    b->swing = self->swing; b->reload = self->reload; b->draw = self->draw;
    b->crouching = self->crouching; b->sprinting = self->sprinting; b->in_water = self->in_water;
    b->life.dead = self->dead; b->life.sleeping = self->sleeping; b->hotbar = self->hotbar;
    /* Whether the body is held comes with every state, how it sits a moment later (OWN_SHOW) */
    if (!self->rests && player_rests(b)) { b->doing = b->doing_arg = 0; b->doing_until = 0; }
    else if (self->rests && !player_rests(b)) { b->doing = self->sleeping ? DOING_LIE : DOING_SIT; b->doing_arg = self->sleeping; b->doing_since = s->tick; b->doing_until = 0; b->seat = 0; b->seat_yaw = b->yaw; if (v3_dist(b->stood, self->pos) > 3) b->stood = before; }
    p->acked = ack;
    /* What the server has not seen yet happens again on top of its state; nobody hears it twice */
    const int events = s->event_count;
    const float yaw = b->yaw, pitch = b->pitch;
    if (p->seq - ack < PREDICT_INPUTS) for (u32 q = ack + 1; (i32)(p->seq - q) >= 0; q++) run(s, me, &p->in[q % PREDICT_INPUTS]);
    s->event_count = events;
    if (p->seq == ack || p->seq - ack >= PREDICT_INPUTS) { b->yaw = yaw; b->pitch = pitch; }
    p->truth = b->body.pos;
    p->started = 1;
    const vec3 err = v3_sub(before, p->truth);
    const float len = v3_len(err);
    if (first || len > JUMP) { p->offset = v3(0, 0, 0); p->snaps += !first; }
    else if (len > NOTICE) {
        p->corrections++; p->error_sum += (double)len; p->error_max = maxf(p->error_max, len);
        p->offset = v3_add(p->offset, err);
    }
    b->body.pos = v3_add(p->truth, p->offset);
}
