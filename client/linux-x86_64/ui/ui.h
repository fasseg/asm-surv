/* Immediate-mode 2D UI on eng_quads. Units are virtual pixels: the screen is 1080 high at scale 1. */
#pragma once
#include "app/assets.h"

typedef struct rect { float x, y, w, h; } rect;
typedef u32 color;                                    /* 0xAABBGGRR, sRGB */
#define RGBA(r, g, b, a) ((color)((u32)(a) << 24 | (u32)(b) << 16 | (u32)(g) << 8 | (u32)(r)))
static inline color fade(color c, float a) { return (c & 0xffffffu) | (u32)((float)(c >> 24) * clampf(a, 0, 1)) << 24; }

/* Palette: soot, bone, rust and a cold signal colour */
#define C_PANEL   RGBA(18, 20, 22, 236)
#define C_PANEL2  RGBA(30, 33, 36, 236)
#define C_SLOT    RGBA(40, 44, 47, 220)
#define C_HOVER   RGBA(66, 71, 74, 235)
#define C_LINE    RGBA(92, 96, 94, 150)
#define C_TEXT    RGBA(226, 221, 208, 255)
#define C_DIM     RGBA(154, 152, 143, 255)
#define C_ACCENT  RGBA(226, 142, 58, 255)
#define C_COLD    RGBA(96, 178, 196, 255)
#define C_FROST   RGBA(150, 218, 232, 255)            /* the cold one, for small letters on a picture */
#define C_GOOD    RGBA(132, 186, 96, 255)
#define C_BAD     RGBA(212, 82, 62, 255)
#define C_CREW    RGBA(142, 172, 240, 255)

typedef struct ui_state {
    float w, h, scale, dt, now;                           /* virtual screen size */
    float mx, my, wheel;
    u32 down, pressed, released;                      /* mouse buttons: 1 left, 2 right, 4 middle */
    int shift, ctrl;
    const eng_input *in;
    int mouse_used;                                   /* the pointer is over something */
    int typing;                                       /* a text field had the keyboard in the last frame, or has it in this one */
} ui_state;
extern ui_state ui;

void ui_begin(const eng_input *in, float width, float height, float scale, float dt, int interactive);
void ui_end(int cursor);
int ui_key(int evdev);                                /* pressed this frame */
int ui_key_typed(int evdev);                          /* pressed or repeating */

void ui_box(rect r, color c, float radius);
void ui_gradient(rect r, color top, color bottom, float radius);
void ui_across(rect r, color left, color right);
void ui_border(rect r, color c, float radius, float width);
void ui_glow(rect r, color c, float radius, float spread);
void ui_panel(rect r);
void ui_line(float x0, float y0, float x1, float y1, float width, color c);
/* The ground from above, x0 z0 at the top left corner, in metres */
void ui_terrain(rect r, float x0, float z0, float x1, float z1, float water);
void ui_arc(float cx, float cy, float radius, float width, float from, float to, color c);   /* turns, clockwise from the top */
void ui_image(rect r, u32 texture, const float uv[4], color c);
void ui_model_icon(rect r, int content_model, color c);
void ui_bar(rect r, float value, color c);

typedef enum align { LEFT, CENTER, RIGHT } align;
void ui_rim(int on);                                                                         /* from now on letters get a dark edge: for text right on the picture, be it snow */
float ui_text(float x, float y, float size, color c, align a, const char *s);                /* y is the top of the line. Returns the width */
float ui_textf(float x, float y, float size, color c, align a, const char *fmt, ...) __attribute__((format(printf, 6, 7)));
/* Condensed headline font, tracking is extra space between letters in em */
float ui_head(float x, float y, float size, float tracking, color c, align a, const char *s);
float ui_mono(float x, float y, float size, color c, const char *s);
float ui_width(const char *s, float size);
float ui_mono_width(const char *s, int bytes, float size);
float ui_wrap(float x, float y, float width, float size, color c, const char *s);            /* returns the height. Alpha 0 only measures */
float ui_wrap_from(float x, float y, float indent, float width, float size, color c, const char *s); /* the first line starts further right */
float ui_fit(float x, float y, float width, float size, color c, const char *s);             /* one line, cut with dots. Returns the width */

void ui_clip(rect r);
void ui_unclip(void);
int ui_hover(rect r);                                 /* respects the clip and modal layers */
int ui_click(rect r);                                 /* left press inside */
/* Eases towards target, one value per key; starts at 0 and is forgotten when not asked for */
float ui_ease(u32 key, float target, float speed);
int ui_item(rect r, const char *label, int enabled, int selected);  /* menu line: large text, no box */
int ui_button(rect r, const char *label, int enabled);
int ui_tab(rect r, const char *label, int selected);
int ui_check(rect r, const char *label, int *value);
int ui_slider(rect r, float *value, float lo, float hi);
int ui_field(rect r, char *buffer, int size, int *focus, const char *placeholder); /* 1 on enter */
enum { FIELD_MASKED = 1 /* a password: shows dots and can't be copied */, FIELD_WRONG = 2, FIELD_DIGITS = 4 /* takes nothing else */, FIELD_ALL = 8 /* all of it is selected when it gets the keyboard */ };
int ui_field_as(rect r, char *buffer, int size, int *focus, const char *placeholder, u32 flags);
void ui_typing(void);                                 /* whoever takes the keyboard says so in every frame */
/* Scroll area: offset is moved by the wheel, content is the full height. Clips until ui_scroll_end. Returns the y to draw at. */
float ui_scroll(rect r, float *offset, float content);
void ui_scroll_end(void);
void ui_tooltip(const char *title, color title_color, const char *body); /* drawn last, by the pointer */
void ui_sound(void (*play)(int kind));                /* 0 hover 1 click 2 error */
void ui_beep(int kind);
/* Everything drawn between these lies on top, and only it reacts */
void ui_modal(int on);
