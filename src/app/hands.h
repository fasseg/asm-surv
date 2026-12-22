/* The first person view: arms, whatever they hold and how both move. */
#pragma once
#include "app/app.h"

typedef struct hands_view {
    float speed, bob_phase, bob, zoom;                      /* head bob phase; 0..1 how much the player walks; camera zoom */
    float dip;                                              /* landing, metres */
    int hidden, building;
} hands_view;
void hands_reset(void);                                     /* a new world: everything is gone */
void hands_hide(void);                                      /* the third person view takes over */
void hands_event(const sim *s, const sim_event *e);         /* the player's own swings, shots, hits and reloads */
void hands_frame(const sim *s, const hands_view *v, float dt);
int hands_tip(vec3 *out);                                   /* the business end of the held thing in the world, 0 if nothing is shown */
