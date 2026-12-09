#pragma once
#include "config.h"

void uartIniciar();                                       // configura a Serial
void uartLer();                                           // lê as linhas do STM32 e repassa os B:
void uartEnviarRecebido(const char* linha, uint16_t tam); // manda R:<linha> ao STM32
void uartEnviarStatus(bool conectado);                    // manda S:WIFI=0/1 ao STM32
void uartEnviarHorario(uint64_t epochMs);                 // manda T:<epoch_ms> ao STM32
