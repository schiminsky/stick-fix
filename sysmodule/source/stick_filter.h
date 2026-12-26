/*
 * stick-fix - camada de leitura do analogico esquerdo
 *
 * Filtro puro (sem dependencias do Switch) para poder ser testado no PC
 * com os CSVs gravados pelo stickdiag.
 *
 * Duas correcoes:
 *  1. Ponte de quedas: o analogico estava firme numa direcao e, de uma amostra
 *     para a outra, despencou (mau contato). Mantem o ultimo valor bom por ate
 *     bridge_samples amostras. Se o contato volta na mesma direcao, a queda some.
 *     Se nao volta, solta (era uma soltura de verdade, so que muito rapida).
 *     Solturas normais passam por valores intermediarios e nao sao afetadas.
 *  2. Zona morta interna com reescala: corta drift pequeno perto do centro
 *     sem perder o alcance maximo.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool    enabled;
    int32_t hold_min;        /* magnitude minima para considerar "segurando firme" */
    int32_t drop_jump;       /* queda de magnitude numa unica amostra que conta como falha */
    int32_t return_min;      /* magnitude que conta como "contato voltou" */
    int32_t angle_tol_deg;   /* tolerancia de angulo para "mesma direcao" */
    int32_t bridge_samples;  /* maximo de amostras segurando o valor (200 amostras/s) */
    int32_t inner_deadzone;  /* zona morta interna (0 = desligada) */
} StickFilterConfig;

typedef struct {
    int32_t last_x, last_y;      /* ultima amostra crua */
    int32_t held_x, held_y;      /* valor segurado durante a ponte */
    int32_t bridge_left;         /* amostras restantes na ponte (0 = fora) */
    bool    has_last;
    /* estatisticas */
    uint32_t bridges_started;
    uint32_t bridges_recovered;  /* contato voltou: queda corrigida */
    uint32_t bridges_expired;    /* nao voltou: era soltura */
    uint32_t samples_bridged;    /* amostras que sairam com o valor segurado */
} StickFilterState;

void stick_filter_default_config(StickFilterConfig *cfg);
void stick_filter_reset(StickFilterState *st);

/* Processa uma amostra crua e devolve o valor filtrado. Retorna true se mudou o valor. */
bool stick_filter_process(const StickFilterConfig *cfg, StickFilterState *st,
                          int32_t raw_x, int32_t raw_y, int32_t *out_x, int32_t *out_y);

#ifdef __cplusplus
}
#endif
