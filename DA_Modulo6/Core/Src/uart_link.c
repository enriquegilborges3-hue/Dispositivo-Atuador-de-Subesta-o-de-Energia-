/*
 * uart_link.c — Recepção por DMA circular + IDLE, FIFO e montagem de linhas
 *
 * O DMA copia sozinho os bytes da USART1 para rxBuf (circular). A interrupção
 * (IDLE, metade ou fim do buffer) chama HAL_UARTEx_RxEventCallback, que copia
 * os bytes novos para a FIFO. As linhas são montadas fora da interrupção.
 */
#include "uart_link.h"
#include "main.h"
#include "cronometro.h"
#include <string.h>

extern UART_HandleTypeDef huart1;

#define RX_BUF_SIZE 256
#define FIFO_SIZE   1024                /* potência de 2 */

static uint8_t  rxBuf[RX_BUF_SIZE];
static uint16_t oldPos = 0;

static uint8_t  fifo[FIFO_SIZE];
static volatile uint16_t fifoHead = 0, fifoTail = 0;

static char     linha[UART_LINHA_MAX];
static uint16_t nLinha = 0;
static uint8_t  descartando = 0;
static volatile uint32_t erros = 0;
static volatile uint32_t ciclosRx = 0;   /* instante do último evento de recepção (medição) */

/* ---------------- FIFO (1 produtor na interrupção, 1 consumidor no loop) ---------------- */
static void fifo_put(const uint8_t *d, uint16_t n)
{
  for (uint16_t i = 0; i < n; i++) {
    uint16_t next = (fifoHead + 1) & (FIFO_SIZE - 1);
    if (next == fifoTail) { erros++; return; }   /* cheia: descarta */
    fifo[fifoHead] = d[i];
    fifoHead = next;
  }
}

static int fifo_get(uint8_t *b)
{
  if (fifoTail == fifoHead) return 0;
  *b = fifo[fifoTail];
  fifoTail = (fifoTail + 1) & (FIFO_SIZE - 1);
  return 1;
}

/* ---------------- Recepção ---------------- */
static void rx_inicia(void)
{
  oldPos = 0;
  HAL_UARTEx_ReceiveToIdle_DMA(&huart1, rxBuf, RX_BUF_SIZE);
}

void uart_link_inicia(void)
{
  rx_inicia();
}

/* Size = posição atual do DMA no rxBuf (1..RX_BUF_SIZE). Quando um pacote termina
   exatamente no fim do buffer, o HAL chama esta função duas vezes com Size = RX_BUF_SIZE
   (fim do DMA e depois IDLE): por isso a posição é normalizada e eventos sem bytes novos
   são ignorados. */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
  if (huart->Instance != USART1) return;
  uint16_t pos = Size % RX_BUF_SIZE;
  if (pos == oldPos) return;
  /* Marca o instante em que estes bytes chegaram. Uma linha só fica legível depois
     do evento que trouxe o seu \n (normalmente o IDLE, ~5 us depois do último byte). */
  ciclosRx = cron_ciclos();
  if (pos > oldPos) {
    fifo_put(&rxBuf[oldPos], pos - oldPos);
  } else {
    fifo_put(&rxBuf[oldPos], RX_BUF_SIZE - oldPos);
    fifo_put(&rxBuf[0], pos);
  }
  oldPos = pos;
}

/* Lixo de boot do ESP (74880 baud) ou ruído geram erro de framing e o HAL aborta a
   recepção: ela é reiniciada aqui. */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1) {
    erros++;
    rx_inicia();
  }
}

/* ---------------- Montagem de linhas ---------------- */
size_t uart_link_le_linha(char *out, size_t max)
{
  uint8_t b;
  while (fifo_get(&b)) {
    if (b == '\r' || b == '\n') {              /* \r ou \n terminam a linha */
      if (descartando) { descartando = 0; nLinha = 0; continue; }
      if (nLinha == 0) continue;               /* linha vazia (ex.: \r\n)   */
      size_t n = (nLinha < max - 1) ? nLinha : max - 1;
      memcpy(out, linha, n);
      out[n] = '\0';
      nLinha = 0;
      return n;
    }
    if (descartando) continue;
    if (nLinha < UART_LINHA_MAX - 1) {
      linha[nLinha++] = (char)b;
    } else {                                   /* longa demais: descarta até o \n */
      descartando = 1;
      nLinha = 0;
      erros++;
    }
  }
  return 0;
}

/* ---------------- Transmissão ---------------- */
/* Bloqueante: a 2 Mbaud, 200 bytes levam ~1 ms. */
void uart_link_envia(char tipo, const char *dados)
{
  uint8_t pre[2] = { (uint8_t)tipo, ':' };
  HAL_UART_Transmit(&huart1, pre, 2, 5);
  HAL_UART_Transmit(&huart1, (uint8_t *)dados, (uint16_t)strlen(dados), 20);
  HAL_UART_Transmit(&huart1, (uint8_t *)"\n", 1, 5);
}

uint32_t uart_link_erros(void)
{
  return erros;
}

uint32_t uart_link_ciclos_rx(void)
{
  return ciclosRx;
}
