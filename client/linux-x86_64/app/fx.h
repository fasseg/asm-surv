/* Particles, streaks of light and flashes. Purely cosmetic. */
#pragma once
#include "app/visual.h"

typedef enum burst { BURST_CHIPS, BURST_SPARKS, BURST_DUST, BURST_SMOKE, BURST_FIRE, BURST_EXPLOSION, BURST_SPLASH, BURST_ENERGY, BURST_LEAVES } burst;
void fx_burst(burst kind, vec3 pos, vec3 normal, float amount, u32 color);
void fx_fire(vec3 pos, float size, float dt);
void fx_torch(vec3 pos, vec3 vel, float size, float dt);   /* flame of a torch in the hand */
void fx_smoke(vec3 pos, float size, float dt, u32 color);
void fx_flash(vec3 pos, float radius, const float rgb[3], float seconds);   /* a light that goes out */

/* What leaves a barrel. DRONE is what machines shoot, red where people's plasma is blue */
typedef enum fx_gun { GUN_PISTOL, GUN_RIFLE, GUN_SHOTGUN, GUN_COIL, GUN_RAIL, GUN_LASER, GUN_TESLA, GUN_PLASMA, GUN_FLAME, GUN_ROCKET, GUN_DRONE, GUN_COUNT } fx_gun;
/* size: 1 in the world, less for the own hands, which are drawn small and close to the eye */
void fx_muzzle(fx_gun gun, vec3 at, vec3 dir, float size);
void fx_follow(vec3 tip);                                   /* every frame: where the end of what is in the own hands is now */
void fx_shot(fx_gun gun, vec3 from, vec3 to);               /* the way of a shot that is there at once: a tracer, a beam, an arc */
void fx_bolt(fx_gun gun, vec3 from, vec3 to);               /* a slow shot went this way in this frame: call it every frame */
void fx_missile(vec3 from, vec3 to, vec3 dir, float half, float flown);     /* an arrow or a spear, half its length, `flown` metres on its way: the same */
void fx_rocket(vec3 from, vec3 to, vec3 dir, float dt);     /* its fire and smoke: the same */
void fx_jet(vec3 pos, vec3 vel, float far, float dt);       /* burning fuel in flight, `far` metres from the nozzle */
/* A line of light from a to b. speed: metres a second its head runs, 0 = all of it at once, fading for `seconds`, or for this frame only with 0.
   glow below 1 is lit by the world */
void fx_streak(vec3 a, vec3 b, u32 color, float width, float glow, float speed, float seconds);

typedef enum fx_stuff { STUFF_DIRT, STUFF_WOOD, STUFF_STONE, STUFF_METAL, STUFF_PLANT } fx_stuff;
/* Something struck it at pos. amount: 1 a bullet. color: of the stuff, 0 for the usual */
void fx_impact(fx_stuff stuff, vec3 pos, vec3 normal, float amount, u32 color);
void fx_blood(vec3 pos, vec3 out, float amount);

void fx_frame(vec3 eye, vec3 wind, float dt);
int fx_lights(eng_light *out, int max);
void fx_open(float sky);                                    /* every frame: how much of the sky is seen from the eye, 0..1 */
void fx_reset(void);
