#include "uart_stm.h"
#include "saidas.h"

static char     linhaUart[TAM_LINHA];   // privadas deste arquivo
static uint16_t tamUart = 0;

void uartIniciar() {
  Serial.setRxBufferSize(1024);              // folga caso a pilha Wi-Fi segure o loop
  Serial.begin(UART_BAUD);
}

// Lê as linhas vindas do STM32 e repassa os "B:" aos receptores
void uartLer() {
  while (Serial.available()) {
    char c = Serial.read();

    if (c == '\n' || c == '\r') {
      if (tamUart > 0) {
        if (linhaUart[0] == 'B' && linhaUart[1] == ':') {
          linhaUart[tamUart] = '\0';                  // termina o texto para o %s
          LOG("[UART] enviar: %s\n", linhaUart + 2);  // +2 pula o "B:"

          // envia a todos os receptores conectados, num único write cada
          linhaUart[tamUart] = '\n';                  // agora a linha termina em \n
          saidasEnviar(linhaUart + 2, tamUart - 1);
        }
        tamUart = 0;                                  // descarta a linha em qualquer caso
      }
    }
    else if (tamUart < TAM_LINHA - 1) {
      linhaUart[tamUart] = c;                         // guarda o byte na posição atual
      tamUart++;                                      // avança a posição
    }
  }
}

// Manda ao STM32 uma linha recebida pelo TCP:  R:<linha>\n
void uartEnviarRecebido(const char* linha, uint16_t tam) {
  Serial.print("R:");
  Serial.write(linha, tam);
  Serial.print("\n");
}

// Avisa o STM32 se há rede:  S:WIFI=1 ou S:WIFI=0
void uartEnviarStatus(bool conectado) {
  if (conectado) {
    Serial.println("S:WIFI=1");
  } else {
    Serial.println("S:WIFI=0");
  }
}