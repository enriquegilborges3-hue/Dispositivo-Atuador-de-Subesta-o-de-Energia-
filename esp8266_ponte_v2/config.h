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

// IPs dos notebooks de cada módulo receptor (cada um roda em um notebook).
// Pegar com "ipconfig" em cada notebook, já conectado ao hotspot
// (Endereço IPv4 do adaptador Wi-Fi). Escrever com VÍRGULAS, não pontos.
// Trocar sempre que mudar de rede ou se o hotspot der outro IP.
// Para testar sozinho com o servidor_teste.py: colocar o IP do seu PC nos três.
IPAddress const IP_M2(192,168,137,125);   // TROCAR: notebook do Módulo 2 (porta 5200)
IPAddress const IP_M3(192,168,137,77);   // TROCAR: notebook do Módulo 3 (porta 5300)
IPAddress const IP_M4(192,168,137,2);   // TROCAR: notebook do Módulo 4 (porta 5400)

// Horário (NTP). O hotspot precisa ter internet para alcançar estes servidores.
// Se o grupo combinar outro servidor (ex.: um notebook na rede local), troque
// aqui: aceita nome ou IP em texto ("192.168.43.10"). Todos os módulos devem
// usar a MESMA fonte de horário para os ts serem comparáveis.
#define NTP_SERVIDOR_1     "pool.ntp.org"
#define NTP_SERVIDOR_2     "a.st1.ntp.br"     // reserva (NTP.br)
#define NTP_ATUALIZA_MS    60000              // nova consulta ao NTP a cada 60 s (mínimo 15 s)
#define PERIODO_HORARIO_MS 1000               // T:<epoch_ms> ao STM32 a cada 1 s

#define N_RECEPTORES 3  //Os receptores do modulo 6: modulo 2, 3 e 4

struct Receptor {
  const char* nome;
  IPAddress   ip;
  uint16_t    porta;
};