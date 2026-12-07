/*
 * cronometro.c — ver cronometro.h
 */
#include "cronometro.h"

void cron_inicia(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;   /* habilita o bloco de trace (DWT) */
  DWT->CYCCNT = 0;
  DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;             /* liga o contador de ciclos */
}

uint32_t cron_us(uint32_t ciclos)
{
  return ciclos / (SystemCoreClock / 1000000u);     /* 96 MHz -> divide por 96 */
}
