/*
 * relogio.c — epoch_ms = deslocamento + HAL_GetTick()
 */
#include "relogio.h"
#include "main.h"

static int64_t deslocamento = 0;
static int     sincronizado = 0;

void relogio_ajusta(uint64_t epoch_ms)
{
  deslocamento = (int64_t)epoch_ms - (int64_t)HAL_GetTick();
  sincronizado = 1;
}

uint64_t relogio_agora_ms(void)
{
  return (uint64_t)(deslocamento + (int64_t)HAL_GetTick());
}

int relogio_sincronizado(void)
{
  return sincronizado;
}
