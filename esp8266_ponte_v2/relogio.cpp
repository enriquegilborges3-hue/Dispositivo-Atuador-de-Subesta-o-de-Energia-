#include "relogio.h"
#include "uart_stm.h"
#include <time.h>
#include <sys/time.h>

/* =============================================================================
 * COMO FUNCIONA
 *   configTime() liga o cliente SNTP do próprio núcleo do ESP8266. Ele roda
 *   em segundo plano (não bloqueia o loop): pergunta o horário ao servidor,
 *   acerta o relógio interno do ESP (com resolução de microssegundos) e repete
 *   a consulta a cada NTP_ATUALIZA_MS para corrigir o desvio do cristal.
 *   Entre as consultas, o ESP conta o tempo sozinho, mesmo sem Wi-Fi.
 *
 *   Este módulo só lê esse relógio (gettimeofday) e o repassa ao STM32.
 *   O horário é UTC (fuso 0), como o contrato espera do epoch.
 * ========================================================================== */

// Antes da 1ª resposta do NTP, o relógio do ESP começa em 1970.
// Qualquer horário depois de 2020 quer dizer "já sincronizou".
#define EPOCH_MINIMO 1577836800UL   // 01/01/2020 00:00:00 UTC

static uint32_t tHorario = 0;       // millis() do último T: enviado
static bool     avisouSinc = false; // já registrou a 1ª sincronização?

/* Intervalo entre consultas ao servidor NTP. O núcleo do ESP8266 chama esta
 * função (ela substitui a versão padrão, que consulta só a cada 1 hora).
 * Em 1 hora o cristal do ESP pode desviar dezenas de ms; a cada 60 s, ~1 ms.
 * Tem que ser extern "C" porque quem chama é a pilha de rede (lwIP), em C. */
extern "C" uint32_t sntp_update_delay_MS_rfc_not_less_than_15000() {
  return NTP_ATUALIZA_MS;
}

void relogioIniciar() {
  static bool iniciado = false;      // o E3 roda a cada reconexão do Wi-Fi;
  if (iniciado) return;              // o cliente NTP só precisa ser ligado 1 vez
  iniciado = true;

  configTime(0, 0, NTP_SERVIDOR_1, NTP_SERVIDOR_2);   // fuso 0 (UTC), sem horário de verão
  LOG("[NTP] consultando %s / %s\n", NTP_SERVIDOR_1, NTP_SERVIDOR_2);
}

bool relogioSincronizado() {
  return time(nullptr) > (time_t)EPOCH_MINIMO;
}

uint64_t relogioAgoraMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000);
}

/* Repassa o horário ao STM32 a cada PERIODO_HORARIO_MS.
 * Repetir (e não mandar só uma vez) cobre o caso de o STM32 resetar: o
 * relogio.c dele volta a "ms desde o boot" até receber o próximo T:. */
void relogioAtender() {
  if (!relogioSincronizado()) return;        // sem horário ainda: o STM32 segue com ms desde o boot

  if (!avisouSinc) {                         // 1ª sincronização: manda já, sem esperar 1 s
    avisouSinc = true;
    LOG("[NTP] sincronizado, epoch = %lu s\n", (unsigned long)time(nullptr));
  }
  else if (millis() - tHorario < PERIODO_HORARIO_MS) {
    return;
  }

  tHorario = millis();
  uartEnviarHorario(relogioAgoraMs());
}
