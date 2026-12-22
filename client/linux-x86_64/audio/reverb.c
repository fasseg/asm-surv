#include "audio/reverb.h"
#include "audio/tools.h"

static const int g_length[LINES] = { 1123, 1361, 1621, 1907, 2213, 2557, 2939, 3407 };
/* frames, own side, other side */
static const struct { int delay; float same, cross; } g_slap[4] = { { 7411, 0.10f, 0.05f }, { 12289, 0.04f, 0.09f }, { 19387, 0.06f, 0.04f }, { 28001, 0.02f, 0.035f } },
    g_early[4] = { { 331, 0.24f, 0.05f }, { 613, 0.08f, 0.18f }, { 1009, 0.14f, 0.06f }, { 1487, 0.05f, 0.10f } };

void reverb_block(reverb *r, const float *in, float *out, float indoor, float size) {
    r->indoor += (indoor - r->indoor) * 0.02f;
    r->size += (size - r->size) * 0.02f;
    const float room = r->indoor, field = 1 - room, scale = 0.5f + r->size;
    const float decay = field * 1.7f + room * (0.35f + 2.4f * r->size);        /* seconds to -60 dB */
    const float bright = field * 0.16f + room * (0.42f - 0.22f * r->size);     /* damping coefficient */
    const float feed = field * 0.055f + room * 0.20f;
    v8 gain;
    for (int k = 0; k < LINES; k++) gain[k] = powf(10, -3 * (float)g_length[k] / (48000 * decay));
    static const v8 sign = { 1, 1, -1, 1, 1, -1, -1, 1 };
    v8 damp;
    memcpy(&damp, r->damp, sizeof damp);
    int early[4];
    for (int k = 0; k < 4; k++) early[k] = (int)((float)g_early[k].delay * scale);
    for (int i = 0; i < MIX_BLOCK; i++, r->at++) {
        const u32 at = r->at;
        const float l = in[2 * i], rr = in[2 * i + 1];
        r->echo[at % ECHO_FRAMES][0] = l;
        r->echo[at % ECHO_FRAMES][1] = rr;
        float slap[2] = { 0 }, near[2] = { 0 };
        for (int k = 0; k < 4; k++) {
            const float *far = r->echo[(at - (u32)g_slap[k].delay) % ECHO_FRAMES], *close = r->echo[(at - (u32)early[k]) % ECHO_FRAMES];
            for (int c = 0; c < 2; c++) {
                slap[c] += far[c] * g_slap[k].same + far[1 - c] * g_slap[k].cross;
                near[c] += close[c] * g_early[k].same + close[1 - c] * g_early[k].cross;
            }
        }
        for (int c = 0; c < 2; c++) r->slap[c] += (slap[c] - r->slap[c]) * 0.22f; /* about 1.9 kHz: trees and hills swallow the rest */
        v8 tap;
        for (int k = 0; k < LINES; k++) tap[k] = r->line[(at - (u32)g_length[k]) % LINE_FRAMES][k];
        damp += (tap - damp) * bright;
        const v8 y = damp * gain;
        const float sum = (y[0] + y[1] + y[2] + y[3] + y[4] + y[5] + y[6] + y[7]) * 0.25f;
        const v8 send = { l, rr, l, rr, l, rr, l, rr };
        const v8 next = y - sum + send * sign * feed;
        memcpy(r->line[at % LINE_FRAMES], &next, sizeof next);
        out[2 * i] += y[0] + y[2] - y[4] + y[6] + field * r->slap[0] + room * near[0];
        out[2 * i + 1] += y[1] - y[3] + y[5] + y[7] + field * r->slap[1] + room * near[1];
    }
    memcpy(r->damp, &damp, sizeof damp);
}
