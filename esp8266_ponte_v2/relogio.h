#pragma once
#include "config.h"

/* =============================================================================
 * relogio — horário NTP (UTC) do DA
 *
 * O ESP pega o horário de um servidor NTP pela rede e repassa ao STM32 na
 * linha T:<epoch_ms> a cada PERIODO_HORARIO_MS. O STM32 já trata essa linha
 * (relogio.c: epoch_ms = deslocamento + HAL_GetTick()) e passa a usar o
 * horário real nos campos ts e tsExecucao dos pacotes.
 * ========================================================================== */

void     relogioIniciar();      // liga o cliente NTP (chamado no E3; só age na 1ª vez)
void     relogioAtender();      // manda T:<epoch_ms> ao STM32 a cada 1 s (depois de sincronizado)
bool     relogioSincronizado(); // já recebeu o horário do servidor NTP?
uint64_t relogioAgoraMs();      // horário atual em ms desde 01/01/1970 (UTC)
