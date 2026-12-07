/*
 * uart_link.h — Enlace UART com o ESP8266 (ponte Wi-Fi)
 *
 * Protocolo por linhas (cada linha termina em \n):
 *   ESP -> STM32   R:{json}      pacote recebido na porta 5600
 *                  T:<epoch_ms>  horário do NTP
 *                  S:<texto>     estado da rede (ex.: S:WIFI=1)
 *   STM32 -> ESP   B:{json}      enviar aos receptores (Módulos 2, 3 e 4)
 *
 * Para testes com a ponte transparente (v1) e o Packet Sender, uma linha
 * que começa direto com '{' também é aceita como pacote recebido.
 */
#ifndef UART_LINK_H
#define UART_LINK_H

#include <stddef.h>
#include <stdint.h>

#define UART_LINHA_MAX 512

void     uart_link_inicia(void);
/* Copia a próxima linha completa para 'out' (sem \r\n). Retorna o tamanho, ou 0 se não há. */
size_t   uart_link_le_linha(char *out, size_t max);
/* Envia "<tipo>:<dados>\n". */
void     uart_link_envia(char tipo, const char *dados);
uint32_t uart_link_erros(void);           /* erros de UART + linhas longas demais */
/* Ciclos do DWT (cronometro.h) no último evento de recepção: é quando os bytes que
   acabaram de chegar (inclusive o \n de uma linha) ficam disponíveis para o loop. */
uint32_t uart_link_ciclos_rx(void);

#endif
