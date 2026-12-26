#include "stick_filter.h"
#include <math.h>

#define STICK_MAX 32767

void stick_filter_default_config(StickFilterConfig *cfg) {
    cfg->enabled        = true;
    cfg->hold_min       = 20000;
    cfg->drop_jump      = 14000;
    cfg->return_min     = 12000;
    cfg->angle_tol_deg  = 35;
    cfg->bridge_samples = 12;     /* 12 x 5 ms = 60 ms */
    cfg->inner_deadzone = 2000;
}

void stick_filter_reset(StickFilterState *st) {
    st->last_x = st->last_y = 0;
    st->held_x = st->held_y = 0;
    st->bridge_left = 0;
    st->has_last = false;
    st->bridges_started = st->bridges_recovered = st->bridges_expired = 0;
    st->samples_bridged = 0;
}

static float mag_of(int32_t x, int32_t y) {
    return sqrtf((float)x * (float)x + (float)y * (float)y);
}

/* true se (ax,ay) e (bx,by) apontam para a mesma direcao, dentro da tolerancia */
static bool same_direction(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t tol_deg) {
    float ma = mag_of(ax, ay), mb = mag_of(bx, by);
    if (ma < 1.0f || mb < 1.0f) return false;
    float c = ((float)ax * (float)bx + (float)ay * (float)by) / (ma * mb);
    return c >= cosf((float)tol_deg * 3.14159265f / 180.0f);
}

static void apply_deadzone(const StickFilterConfig *cfg, int32_t *x, int32_t *y) {
    if (cfg->inner_deadzone <= 0) return;
    float m = mag_of(*x, *y);
    if (m <= (float)cfg->inner_deadzone) { *x = 0; *y = 0; return; }
    float scaled = (m - (float)cfg->inner_deadzone) * (float)STICK_MAX / (float)(STICK_MAX - cfg->inner_deadzone);
    if (scaled > STICK_MAX) scaled = STICK_MAX;
    float k = scaled / m;
    int32_t nx = (int32_t)lrintf((float)*x * k), ny = (int32_t)lrintf((float)*y * k);
    if (nx > STICK_MAX) nx = STICK_MAX; else if (nx < -STICK_MAX) nx = -STICK_MAX;
    if (ny > STICK_MAX) ny = STICK_MAX; else if (ny < -STICK_MAX) ny = -STICK_MAX;
    *x = nx; *y = ny;
}

bool stick_filter_process(const StickFilterConfig *cfg, StickFilterState *st,
                          int32_t raw_x, int32_t raw_y, int32_t *out_x, int32_t *out_y) {
    int32_t x = raw_x, y = raw_y;

    if (!cfg->enabled) { *out_x = x; *out_y = y; return false; }

    const float m = mag_of(raw_x, raw_y);

    if (st->bridge_left > 0) {
        const bool same = same_direction(raw_x, raw_y, st->held_x, st->held_y, cfg->angle_tol_deg);
        const float recover_mag = mag_of(st->held_x, st->held_y) - (float)cfg->drop_jump / 2.0f;
        if (same && m >= recover_mag) {
            /* contato voltou na mesma direcao: a queda foi corrigida */
            st->bridges_recovered++;
            st->bridge_left = 0;
        } else if (!same && m >= (float)cfg->return_min) {
            /* usuario foi para outra direcao: solta na hora */
            st->bridges_expired++;
            st->bridge_left = 0;
        } else if (--st->bridge_left == 0) {
            st->bridges_expired++;        /* nao voltou: era soltura de verdade */
        } else {
            x = st->held_x; y = st->held_y;
            st->samples_bridged++;
        }
    } else if (st->has_last) {
        const float lm = mag_of(st->last_x, st->last_y);
        /* firme numa direcao e despencou numa unica amostra */
        if (lm >= (float)cfg->hold_min && lm - m >= (float)cfg->drop_jump && cfg->bridge_samples > 0) {
            st->held_x = st->last_x; st->held_y = st->last_y;
            st->bridge_left = cfg->bridge_samples;
            st->bridges_started++;
            st->samples_bridged++;
            x = st->held_x; y = st->held_y;
        }
    }

    st->last_x = raw_x; st->last_y = raw_y; st->has_last = true;

    apply_deadzone(cfg, &x, &y);
    *out_x = x; *out_y = y;
    return x != raw_x || y != raw_y;
}
