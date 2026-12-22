/* Opens a real window from C and walks through the platform API. */
#include "engine.h"
#include <stdio.h>

static int inits, shutdowns, user_ok = 1, ordered = 1;
static uint64_t updates, first_area, max_area;

static void on_init(void *user) { inits++; user_ok &= user == &inits; }
static void on_shutdown(void *user) { shutdowns++; user_ok &= user == &inits; }

static void on_update(void *user, const eng_frame *f) {
    static double last = -1;
    user_ok &= user == &inits;
    ordered &= f->time > last && f->dt >= 0;
    last = f->time;
    const uint64_t area = (uint64_t)f->width * f->height;
    if (!first_area) first_area = area;
    if (area > max_area) max_area = area;
    switch (updates++) {
        case 20: eng_mouse_capture(1); eng_mouse_capture(1); break;
        case 40: eng_mouse_capture(0); eng_mouse_capture(0); break;
        case 50: eng_fullscreen(1); break;
        case 110: eng_fullscreen(0); break;
        case 150: eng_quit(); break;
    }
}

int main(void) {
    const eng_desc desc = {
        .title = "engine-asm window test", .width = 640, .height = 480, .flags = ENG_VSYNC,
        .init = on_init, .update = on_update, .shutdown = on_shutdown, .user = &inits,
    };
    const int rc = eng_run(&desc);
    const int ok = rc == 0 && inits == 1 && shutdowns == 1 && updates == 151 && user_ok && ordered && max_area > first_area;
    printf("window test: %s (rc %d, updates %lu, area %lu -> %lu)\n", ok ? "ok" : "FAIL", rc, updates, first_area, max_area);
    return !ok;
}
