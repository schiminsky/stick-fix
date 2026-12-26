/*
 * replay - roda o filtro do stick-fix no PC sobre os CSVs do stickdiag.
 *
 *   gcc -O2 -I../sysmodule/source replay.c ../sysmodule/source/stick_filter.c -lm -o replay
 *   ./replay ../logs/log_00.csv [quedas_simuladas]
 *
 * Sem o segundo argumento: mostra o que o filtro faria com a gravacao real
 * (quantas pontes abriria e quanto atrasaria as solturas de verdade).
 * Com quedas_simuladas = N: injeta N quedas de mau contato (10 a 60 ms indo para
 * 0,0 enquanto o analogico esta firme) e compara erro sem e com o filtro.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "stick_filter.h"

#define MAXN 200000
static int xs[MAXN], ys[MAXN], ix[MAXN], iy[MAXN];

static double mag(int x, int y) { return sqrt((double)x * x + (double)y * y); }

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "uso: %s log.csv [quedas]\n", argv[0]); return 1; }
    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 1; }
    char line[256]; int n = 0;
    fgets(line, sizeof line, f);
    while (fgets(line, sizeof line, f) && n < MAXN) {
        unsigned long s; double t; int x, y, mode;
        if (sscanf(line, "%lu,%lf,%d,%d,%d", &s, &t, &x, &y, &mode) == 5 && mode == 0) { xs[n] = x; ys[n] = y; n++; }
    }
    fclose(f);
    int drops = argc > 2 ? atoi(argv[2]) : 0;

    memcpy(ix, xs, sizeof(int) * n); memcpy(iy, ys, sizeof(int) * n);
    int injected = 0, injected_samples = 0;
    srand(1234);
    for (int tries = 0; injected < drops && tries < 100000; tries++) {
        int i = 1 + rand() % (n - 20);
        int len = 2 + rand() % 11;   /* 2..12 amostras = 10..60 ms */
        int ok = 1;
        for (int k = -1; k <= len; k++) if (mag(xs[i + k], ys[i + k]) < 24000) { ok = 0; break; }
        for (int k = -3; k <= len + 3 && ok; k++) if (ix[i + k] != xs[i + k]) ok = 0;
        if (!ok) continue;
        for (int k = 0; k < len; k++) { ix[i + k] = 0; iy[i + k] = 0; }
        injected++; injected_samples += len;
    }

    StickFilterConfig cfg; stick_filter_default_config(&cfg);
    StickFilterState st; stick_filter_reset(&st);
    StickFilterConfig cfg_nodz = cfg; cfg_nodz.inner_deadzone = 0;
    StickFilterState st2; stick_filter_reset(&st2);

    double err_raw = 0, err_filt = 0; int bad_raw = 0, bad_filt = 0, changed_nodz = 0;
    for (int i = 0; i < n; i++) {
        int ox, oy, ox2, oy2;
        stick_filter_process(&cfg, &st, ix[i], iy[i], &ox, &oy);
        stick_filter_process(&cfg_nodz, &st2, ix[i], iy[i], &ox2, &oy2);
        if (ox2 != ix[i] || oy2 != iy[i]) changed_nodz++;
        /* referencia: gravacao original (sem quedas), comparada sem zona morta */
        double er = mag(ix[i] - xs[i], iy[i] - ys[i]);
        double ef = mag(ox2 - xs[i], oy2 - ys[i]);
        err_raw += er; err_filt += ef;
        if (er > 8000) bad_raw++;
        if (ef > 8000) bad_filt++;
    }
    printf("%s: %d amostras (%.1f s)\n", argv[1], n, n / 200.0);
    if (drops) printf("  quedas injetadas: %d (%d amostras)\n", injected, injected_samples);
    printf("  pontes abertas: %u  corrigidas: %u  expiradas: %u  amostras seguradas: %u\n",
           st2.bridges_started, st2.bridges_recovered, st2.bridges_expired, st2.samples_bridged);
    printf("  amostras alteradas pela ponte: %d\n", changed_nodz);
    printf("  amostras muito erradas (>8000 do original): sem filtro %d  com filtro %d\n", bad_raw, bad_filt);
    printf("  erro medio: sem filtro %.0f  com filtro %.0f\n", err_raw / n, err_filt / n);
    return 0;
}
