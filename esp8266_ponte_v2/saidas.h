#pragma once
#include "config.h"

void saidasAtender();                                // mantém as conexões com M2, M3 e M4 (E9)
void saidasEnviar(const char* dados, uint16_t tam);  // envia a todos os receptores conectados