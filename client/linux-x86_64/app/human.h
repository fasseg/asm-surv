/* A person as others see him: body, clothes, held thing. Any number of them, driven by plain state. */
#pragma once
#include "app/held.h"

typedef struct human_state {
    vec3 pos, vel;                                          /* feet, m/s */
    float yaw, pitch;                                       /* where he looks */
    float hp;                                               /* losses make him flinch */
    u16 held, worn[WEAR_COUNT];                             /* item indices or NONE16 */
    u8 airborne, crouching, swinging, aiming, shooting, dead;
    u8 blow;                                                /* the game told a blow just now: its number in its row + 1 (player.blow) */
    float draw;                                             /* 0..1, bows and throws */
    u8 empty;                                               /* nothing is loaded */
    u32 look;                                               /* see look_of in sim/sim.h */
    u8 sprinting, in_water, asleep;
    u8 doing, doing_arg; float doing_time;                  /* doing_kind, e.g. which emote, seconds since it began */
    u8 hits, hit_from;                                      /* counts up with every blow taken; where the last came from: 0 front, 1 right, 2 back, 3 left */
    float talk;                                             /* seconds a chat line of theirs still shows */
} human_state;

typedef struct human {
    rig body, hair, jeans, worn[WEAR_COUNT];
    rig held; thing thing; xform inside, held_at; float size;
    /* How he carries it before him if it takes both hands; laden: he does */
    struct { thing thing; xform inside; float size, deep; } load; u8 laden;
    u16 held_item, worn_item[WEAR_COUNT];
    u8 fine, open;                                          /* seen large enough for the eyes, for the inside of the mouth. See leave_out */
    u32 look; int cover;                                    /* what body and clothes were made for; what is left of the hair, see dress */
    int shown, fresh;                                       /* all zero = nobody. fresh: something on him has no pose yet */
    u8 came;                                                /* seen for the first time: what he does began before, and is shown as done */
    gait_ease ease;
    /* Eased: the drawn string, the hand at it, seconds at full draw, since the shot, until the next arrow is on the string */
    float waited;                                           /* since the last pose */
    float draw, pulled, full, fired, fetch, cocked, whirl, spin;
    float swing; int was_swinging, was_shooting;
    /* What he is seen doing: the blow that plays, seconds in the air, since landing, since dying, since the last hit */
    const pak_clip *blow_clip; int blow, swimming;
    float aloft, afloat, air, fell, landed, dead_for, hit_for, talk, gaze_yaw, gaze_pitch;
    u8 was_air, was_dead, hits_seen, hit_way;
    float natural, placed, second;                          /* shares: held as the hand hangs, at a place of its own, by the other hand */
    place spot;                                             /* that place, eased */
    u8 snap;                                                /* a shot came: the gun is where it is fired from at once */
    u8 loose;                                               /* a clip has the arms: what is held only goes with its hand */
    /* Which blow of its row this is, by which the swing is picked. The game says it, a moment before or after the blow is
       seen to begin: told + 1 and seconds since, waiting for its blow; guessed: the blow began without it; echo: its word
       came after it, and the blow that seems to begin next is the same one; recast: the guess was wrong */
    u8 chain, told, guessed, echo, recast; float told_for;
    /* Seats and beds, where the game puts him at once. The body walks there, and back: where it was shown last and where it sets
       out from, seconds since, seconds until it had arrived, what it gets up from (2 lying, 3: it only walks back, 4 the
       ground he sat on), how it goes meanwhile. going: on the way there. hurry: he was sent off while he got up */
    xform stood, from; float moved, way; u8 was_resting, was_lying, rise, walks, going, hurry; vec3 goes; float faces;
    /* That way: seconds on it, where the body looks, the corners of the bed still to go round */
    float went_for, heads; vec3 round[2]; u8 rounds;
    /* A bed is got into from beside it: which kind (1 bed, 2 roll on the ground), from which side, where he stands for it,
       its middle and half its width and length */
    u8 bed, bed_left, was_bed, was_ground; xform edge, cot; float cot_half[2]; float sought, drop;
    /* Who dies on the way goes on for a moment: how he went, how far the body still gets, which way it falls (1 ahead, 2 back) */
    vec3 went, slide; u8 falls;
    float skirt[4][2], skirt_v[4][2], splay[2];              /* the coat's panels */
    vec3 tip; int tip_shown;                                /* the business end of what he holds, in the world: flame, muzzle */
} human;

/* Whether a crowd's member needs a new pose this frame: always up close, every few frames far away or out of sight.
 * dist: metres as he looks, less through a scope. who spreads them over the frames. */
int human_due(const human *h, float dist, u32 who, u32 frame);
/* Shows him this frame. pose 0 keeps the last pose, see human_due. */
void human_show(human *h, const content *c, const human_state *st, float dt, int pose);
void human_free(human *h);

/* The colours of a look, for the arms one sees of oneself */
u32 look_skin_tint(look_parts l);
u32 look_shirt_tint(look_parts l);

/* Wearables are modelled where they sit on the body. This is their middle, at part `up` of their height. */
vec3 worn_middle(const vis *v, float up);
