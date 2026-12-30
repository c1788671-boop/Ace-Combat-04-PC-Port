/* How AC4's flight display is drawn smaller, see ps2_hud.h. */
#include "ps2_hud.h"
#include <math.h>

/* 0..47 x, y and the still column, 48..58 the size in 1/1024, 59 already placed, 60..63 "this is a note", or one for a target */
#define MARK 0xAull
#define AT_TARGET 0xCull

u64 ps2_hud_write(const ps2_hud_note *n) {
    u64 size = (u64)lrintf(fminf(fmaxf(n->size, 0.0f), 1.99f) * 1024.0f);
    return ((u64)n->x & 0xFFFFu) | ((u64)n->y & 0xFFFFu) << 16 | ((u64)n->still & 0xFFFFu) << 32
         | size << 48 | (u64)(n->placed != 0) << 59 | (n->target ? AT_TARGET : MARK) << 60;
}

int ps2_hud_read(u64 v, ps2_hud_note *n) {
    if (v >> 60 != MARK && v >> 60 != AT_TARGET) return 0;
    n->x = (int)(v & 0xFFFFu);
    n->y = (int)(v >> 16 & 0xFFFFu);
    n->still = (int)(v >> 32 & 0xFFFFu);
    n->size = (float)(v >> 48 & 0x7FFu) / 1024.0f;
    n->placed = (int)(v >> 59 & 1u);
    n->target = v >> 60 == AT_TARGET;
    return 1;
}

void ps2_hud_fit(const ps2_hud_note *n, float off_x, float off_y, float squeeze, float scale[2], float move[2]) {
    float x = (float)n->x / 16.0f - off_x + 0.5f, y = (float)n->y / 16.0f - off_y + 0.5f, still = (float)n->still / 16.0f - off_x + 0.5f;
    scale[0] = scale[1] = 1.0f;
    move[0] = move[1] = 0.0f;
    if (n->placed) return;
    scale[0] = n->size * squeeze;
    scale[1] = n->size;
    move[0] = still + (x - x * n->size - still) * squeeze;
    move[1] = y - y * n->size;
}

void ps2_hud_line(const float a[2], const float b[2], float pixel, float corner[4][2]) {
    float dx = (b[0] - a[0]) * pixel, dy = b[1] - a[1], len = sqrtf(dx * dx + dy * dy), x, y;
    if (!(len > 1e-6f)) { dx = 1.0f; dy = 0.0f; len = 0.0f; }
    else { dx /= len; dy /= len; }
    x = 0.5f * dx / pixel;          /* half a row along it, in pixels */
    y = 0.5f * dy;
    for (int i = 0; i < 4; i++) {
        const float *end = i < 2 ? a : b;
        float side = i == 0 || i == 3 ? 1.0f : -1.0f;
        corner[i][0] = end[0] - (len > 0.0f ? x : 0.0f) - side * 0.5f * dy / pixel;
        corner[i][1] = end[1] - (len > 0.0f ? y : 0.0f) + side * 0.5f * dx;
    }
}

float ps2_hud_rung(float p[2], float roll, float pixel, float size) {
    float s = sinf(roll), c = cosf(roll), x = p[0] * pixel, y = p[1], along = (x * c - y * s) * size, up = x * s + y * c;
    p[0] = (along * c + up * s) / pixel;
    p[1] = up * c - along * s;
    return up;
}
