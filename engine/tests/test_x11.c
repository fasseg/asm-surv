/* Opens the window on X11 and plays keys, buttons, wheel and motion to it through the X server (XTEST), captured and
 * not. The server must be one to play with: what is sent goes to whatever has the focus. */
#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xtest.h>

enum { KEY_W = 17, KEY_A = 30, LEFT = 1, WHEEL_UP = 4 };
extern uint32_t g_x_window;      /* inside the engine */
static xcb_connection_t *x;
static uint64_t updates;
static int failed, presses, typed, clicks, held;
static float dx, dy, wheel;
static char text[64];

#define CHECK(c) do { if (!(c)) { printf("update %lu: %s\n", updates, #c); failed = 1; } } while (0)
static void send(uint8_t type, uint8_t detail, int px, int py) { xcb_test_fake_input(x, type, detail, 0, XCB_NONE, (int16_t)px, (int16_t)py, 0); xcb_flush(x); }
static int down(const eng_input *in, int k) { return in->keys_down[k >> 6] >> (k & 63) & 1; }
static void forget(void) { presses = typed = clicks = 0; dx = dy = wheel = 0; text[0] = 0; }

static void on_update(void *user, const eng_frame *f) {
    (void)user;
    const eng_input *in = eng_input_get();
    presses += in->keys_pressed[0] >> KEY_W & 1; typed += in->keys_typed[0] >> KEY_A & 1; clicks += in->buttons_pressed & 1;
    dx += in->mouse_dx; dy += in->mouse_dy; wheel += in->wheel;
    if (strlen(text) + strlen(in->text) < sizeof text) strcat(text, in->text);
    if (updates > 220 && updates < 260) eng_mouse_capture(1);
    switch (updates++) {
        case 30: xcb_set_input_focus(x, XCB_INPUT_FOCUS_POINTER_ROOT, g_x_window, XCB_CURRENT_TIME); xcb_flush(x); break;
        case 50: CHECK(in->focused); forget(); send(XCB_KEY_PRESS, KEY_W + 8, 0, 0); break;
        case 60: CHECK(down(in, KEY_W) && presses == 1 && !strcmp(text, "w")); send(XCB_KEY_RELEASE, KEY_W + 8, 0, 0); break;
        case 70: CHECK(!down(in, KEY_W)); send(XCB_KEY_PRESS, KEY_A + 8, 0, 0); break;
        case 160: held = typed; send(XCB_KEY_RELEASE, KEY_A + 8, 0, 0); break;      /* long enough to repeat */
        case 170: CHECK(held > 2 && !down(in, KEY_A));
                  xcb_warp_pointer(x, XCB_NONE, g_x_window, 0, 0, 0, 0, 100, 60); xcb_flush(x); break;
        case 180: CHECK(in->mouse_x == 100 && in->mouse_y == 60);
                  forget(); send(XCB_BUTTON_PRESS, LEFT, 0, 0); break;
        case 190: CHECK((in->buttons & 1) && clicks == 1); send(XCB_BUTTON_RELEASE, LEFT, 0, 0); break;
        case 200: CHECK(!in->buttons); send(XCB_BUTTON_PRESS, WHEEL_UP, 0, 0); send(XCB_BUTTON_RELEASE, WHEEL_UP, 0, 0); break;
        case 210: CHECK(wheel == -10); break;
        case 230: forget(); for (int i = 0; i < 100; i++) send(XCB_MOTION_NOTIFY, 1, 25, -9); break;   /* farther than the window is wide */
        case 250: CHECK(fabsf(dx - 2500) < 1 && fabsf(dy + 900) < 1); break;
        case 262: eng_mouse_capture(0); break;
        case 270: xcb_warp_pointer(x, XCB_NONE, g_x_window, 0, 0, 0, 0, 40, 50); xcb_flush(x); break;
        case 280: CHECK(in->mouse_x == 40 && in->mouse_y == 50); CHECK(f->width >= 320); eng_quit(); break;
    }
}

int main(void) {
    setenv("WAYLAND_DISPLAY", "none", 1);
    x = xcb_connect(0, 0);
    if (xcb_connection_has_error(x)) { fprintf(stderr, "test_x11: no X server\n"); return 2; }
    const eng_desc desc = { .title = "engine-asm X11 test", .width = 640, .height = 480, .flags = ENG_VSYNC, .update = on_update };
    const int rc = eng_run(&desc) || failed;
    if (rc) printf("motion %.1f %.1f, wheel %.1f, repeats %d, text \"%s\"\n", (double)dx, (double)dy, (double)wheel, held, text);
    printf("X11 test: %s\n", rc ? "FAIL" : "ok");
    return rc;
}
