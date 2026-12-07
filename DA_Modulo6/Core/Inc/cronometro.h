/*
 * cronometro.h — Medição de tempo em ciclos de clock (contador DWT do Cortex-M4)
 *
 * O DWT->CYCCNT conta os ciclos do processador (96 MHz => 1 ciclo ~ 10,4 ns).
 * Serve para medir intervalos curtos com resolução de microssegundos, o que o
 * HAL_GetTick() (1 ms) não consegue. Usado para medir o requisito de 10 ms.
 *
 * Uso:  uint32_t t0 = cron_ciclos();  ...  uint32_t us = cron_us(cron_ciclos() - t0);
 * A subtração em uint32_t funciona mesmo quando o contador dá a volta (a cada ~44 s),
 * desde que o intervalo medido seja menor que isso.
 */
#ifndef CRONOMETRO_H
#define CRONOMETRO_H

#include "main.h"                 /* traz o CMSIS (DWT, CoreDebug, SystemCoreClock) */

void cron_inicia(void);           /* liga o contador; chamado uma vez no E1 */

static inline uint32_t cron_ciclos(void) { return DWT->CYCCNT; }

/* Converte ciclos em microssegundos. */
uint32_t cron_us(uint32_t ciclos);

#endif
