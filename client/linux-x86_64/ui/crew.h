/* Crews, locks, unstuck. All of it only in a world with others. */
#pragma once
#include "app/app.h"
#include "ui/ui.h"

void crew_draw(sim *s, rect r);
int crew_escape(void);                                                  /* 1: Esc closed a question */
void crew_event(const sim *s, const sim_event *e);                      /* EV_CREW, EV_LOCK */
void unstuck_draw(const sim *s);
const char *person_name(const sim *s, u32 person);                       /* what they call themselves, "Somebody" when unknown */
/* 0 or why, in text: taking apart, upgrading, wiring; opening */
const char *piece_refused(const sim *s, u32 at, char *text, size_t size);
const char *piece_locked(const sim *s, u32 at, char *text, size_t size);
const char *piece_lock_hint(const sim *s, char *text, size_t size);    /* for the piece under the crosshair, 0 if it isn't ours to lock */
void piece_lock_next(const sim *s);
