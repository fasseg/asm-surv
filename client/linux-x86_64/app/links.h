/* What runs between devices: cables, pipes and tracks, and the goods on their way. Drawn from the links alone. */
#pragma once
#include "app/visual.h"

void links_reset(void);                                     /* after vis_reset */
void links_frame(const sim *s, float dt);
void links_disturb(vec3 pos);                               /* a piece came or went here: what runs over it is laid anew */
void links_cover(u32 *cells);                               /* no grass where pipes and tracks lie, see eng_cover_get */
void links_show(const sim *s, int kind);                    /* building mode's coloured lines of one link_kind, -1 = all */
