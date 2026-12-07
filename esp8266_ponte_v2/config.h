#pragma once
#include <ESP8266WiFi.h>
#include "credenciais.h"

const char HOSTNAME[]  = "da-modulo6";

const uint16_t TCP_PORT  = 5600;

// 0 = UART limpa, só dados (versão para o STM32, UART_BAUD = 2Mbaud)
// 1 = logs na Serial (só para testes com o Serial Monitor, a UART_BAUD = 115200)
#define DEBUG_LOG 0

#if DEBUG_LOG
  #define LOG(...) Serial.printf(__VA_ARGS__)
  #define UART_BAUD 115200
#else
  #define LOG(...)
  #define UART_BAUD 2000000
#endif

// Limites da rede
#define TAM_LINHA 512
#define MAX_CLIENTES 4 

IPAddress const IP_PC(100.100.100.10);   // IP do PC que roda o servidor_teste.py (trocar ao mudar de rede)

#define N_RECEPTORES 3  //Os receptores do modulo 6: modulo 2, 3 e 4

struct Receptor {
  const char* nome;
  IPAddress   ip;
  uint16_t    porta;
};