/*
 * relogio.h — Horário em epoch ms (UTC), ajustado pelo NTP do ESP (linha T:)
 */
#ifndef RELOGIO_H
#define RELOGIO_H

#include <stdint.h>

void     relogio_ajusta(uint64_t epoch_ms);   /* chamado ao receber T:<epoch_ms>      */
uint64_t relogio_agora_ms(void);              /* epoch ms; antes do 1º ajuste = ms desde o boot */
int      relogio_sincronizado(void);

#endif
