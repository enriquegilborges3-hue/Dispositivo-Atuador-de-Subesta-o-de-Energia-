/* =============================================================================
 * Módulo servidor — servidor TCP na porta 5600
 * =============================================================================
 * Recebe os pacotes dos emissores (M2 e, no comando manual, M3), monta as
 * linhas (NDJSON) e repassa cada linha completa ao STM32 como R:<linha>.
 *
 * Cada emissor conectado ocupa um "slot" (até MAX_CLIENTES).
 * Proteção contra conexões mortas ("zumbis"), parte do E8 do diagrama:
 *   - keepAlive(2,1,3): conexão ociosa por 2 s recebe uma sonda por segundo;
 *     após 3 sondas sem resposta a pilha TCP a fecha (~5 s) e o slot é liberado.
 *   - despejo: se todos os slots estiverem ocupados quando chega uma conexão
 *     nova, o slot há mais tempo sem dados é derrubado e cede o lugar.
 * ========================================================================== */

#include "servidor.h"
#include "uart_stm.h"

static WiFiServer server(TCP_PORT);                      // socket em escuta na 5600

// Vetores paralelos: o índice i de todos eles se refere ao mesmo slot.
static WiFiClient clients[MAX_CLIENTES];                 // conexão aceita em cada slot
static bool       clienteAtivo[MAX_CLIENTES];            // true enquanto o slot está ocupado
static char       buffer_linha[MAX_CLIENTES][TAM_LINHA]; // linha sendo montada em cada slot
static uint16_t   tamLinha[MAX_CLIENTES];                // bytes já guardados na linha de cada slot
static uint32_t   tUltDado[MAX_CLIENTES];                // millis() do último byte recebido em cada slot


// Abre o servidor TCP. (Pelo diagrama é ação do E3.)
// Chamada no E3, a cada vez que a rede sobe. O socket de escuta sobrevive
// às quedas do Wi-Fi, então ele só é aberto na primeira vez.
void servidorIniciar() {
  static bool aberto = false;
  if (aberto) return;

  server.begin();
  server.setNoDelay(true);                    // desliga o Nagle: envia na hora, sem agrupar
  aberto = true;
  LOG("[TCP] servidor aberto na porta %u\n", TCP_PORT);
}


// Aceita emissores novos e lê os já conectados. Chamada a cada volta do loop.
void servidorAtender() {

  // ---------- Aceitar emissores novos ----------
  WiFiClient novo = server.accept();
  if (novo) {
    int livre = -1;

    // procura o primeiro slot livre
    for (int i = 0; i < MAX_CLIENTES; i++) {
      if (!clienteAtivo[i]) {
        livre = i;
        break;
      }
    }

    // lotou: despeja o slot há mais tempo sem dados (provável zumbi)
    if (livre == -1) {
      int pior = 0;
      for (int i = 1; i < MAX_CLIENTES; i++) {
        if ((millis() - tUltDado[i]) > (millis() - tUltDado[pior])) {
          pior = i;
        }
      }

      LOG("[TCP] servidor cheio: despejando slot %d (%lu ms sem dados)\n",
          pior, millis() - tUltDado[pior]);
      clients[pior].stop();                   // fecha a conexão do zumbi
      clienteAtivo[pior] = false;             // marca o slot como livre
      livre = pior;                           // a conexão nova vai para este slot
    }

    // a partir daqui sempre há um slot livre: guarda a conexão
    clients[livre] = novo;                    // 1º guarda...
    clients[livre].setNoDelay(true);          // ...depois configura: sem Nagle
    clients[livre].keepAlive(2, 1, 3);        // detecta zumbi em ~5 s
    clienteAtivo[livre] = true;
    tamLinha[livre] = 0;                      // começa com a linha vazia
    tUltDado[livre] = millis();               // recém-chegado conta como "acabou de falar"
    LOG("[TCP] cliente %s no slot %d\n",
        clients[livre].remoteIP().toString().c_str(), livre);
  }

  // ---------- Atender cada emissor conectado ----------
  for (int i = 0; i < MAX_CLIENTES; i++) {
    if (!clienteAtivo[i]) continue;           // slot vazio: pula

    // (a) monta as linhas byte a byte; cada linha completa vai ao STM32 como R:
    while (clients[i].available()) {
      tUltDado[i] = millis();                 // este emissor está vivo
      char c = clients[i].read();

      if (c == '\n' || c == '\r') {           // fim de linha
        if (tamLinha[i] > 0) {                // ignora linhas vazias (ex.: o \n depois do \r)
          uartEnviarRecebido(buffer_linha[i], tamLinha[i]);
          tamLinha[i] = 0;
        }
      }
      else if (tamLinha[i] < TAM_LINHA - 1) { // ainda cabe: guarda o byte
        buffer_linha[i][tamLinha[i]] = c;
        tamLinha[i]++;
      }
      // não coube: o byte é ignorado (linha longa demais é cortada)
    }

    // (b) emissor fechou a conexão (ou o keepalive a derrubou): libera o slot
    if (!clients[i].connected()) {
      clients[i].stop();
      clienteAtivo[i] = false;
      LOG("[TCP] slot %d liberado\n", i);
    }
  }
}
