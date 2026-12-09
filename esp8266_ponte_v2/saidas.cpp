/* =============================================================================
 * Módulo saidas — conexões de saída com os Módulos 2, 3 e 4 (E9)
 * =============================================================================
 * O DA é cliente das portas 5200 (M2), 5300 (M3) e 5400 (M4), para onde envia
 * o 1/1, o 102/1 e o 102/11 que o STM32 manda pela UART (linhas B:).
 *   saidasAtender(): detecta queda e reconecta cada receptor a cada 500 ms.
 *   saidasEnviar():  envia uma linha a todos os receptores conectados,
 *                    inteira ou nada (nunca meia linha no fluxo TCP).
 * ========================================================================== */

#include "saidas.h"

// Para quem o DA envia: cada módulo roda em um notebook diferente, então
// cada receptor tem o seu IP (IP_M2/IP_M3/IP_M4, no config.h).
static Receptor receptores[N_RECEPTORES] = {
  { "M2", IP_M2, 5200 },
  { "M3", IP_M3, 5300 },
  { "M4", IP_M4, 5400 },
};

static WiFiClient saida[N_RECEPTORES];        // conexão de saída com cada receptor
static uint32_t   tTentativa[N_RECEPTORES];   // millis() da última tentativa de conexão
static bool       saidaAntes[N_RECEPTORES];   // estava conectado na volta anterior? (detecta queda)
static uint32_t tUltTentativa;            // última tentativa de QUALQUER receptor

// Mantém as conexões com os receptores. Chamada a cada volta do loop, no E4.
void saidasAtender() {
  for (int k = 0; k < N_RECEPTORES; k++) {

    // detecta a queda (borda de descida: estava conectado e agora não está)
    bool conectadoAgora = saida[k].connected();
    if (saidaAntes[k] && !conectadoAgora) {
      LOG("[SAIDA] desconectado do %s\n", receptores[k].nome);
    }
    saidaAntes[k] = conectadoAgora;

    // reconecta cada receptor a cada 500 ms.
    // connect() é bloqueante: se o receptor estiver fora do ar (ou atrás de um
    // firewall), espera o timeout inteiro (medido: ~51 ms com setTimeout(50)).
    // Por isso: no máximo 1 tentativa a cada ~167 ms, para todos os receptores.
    // Handshake bem-sucedido medido: 4 a 15 ms.
    if (!saida[k].connected()
        && millis() - tTentativa[k] >= 500 
        && millis() - tUltTentativa >= 500 / N_RECEPTORES) {

      tTentativa[k] = millis();
      tUltTentativa = millis();
      saida[k].setTimeout(50);
      uint32_t t0 = micros();
      bool ok = saida[k].connect(receptores[k].ip, receptores[k].porta);
      uint32_t duracao = micros() - t0;
      LOG("[SAIDA] %s: connect %s em %lu us\n", receptores[k].nome, ok ? "ok" : "falhou", duracao);

      if (ok) {
        saida[k].setNoDelay(true);            // desliga o Nagle nesta conexão
      }

      return;                                 // no máximo uma tentativa por volta do loop

    }
  }
}


/* -----------------------------------------------------------------------------
 * saidasEnviar — envia uma linha (já terminada em \n) a todos os receptores
 * -----------------------------------------------------------------------------
 * REGRA: "a linha inteira ou nada".
 *
 * Por quê: no teste com o grupo (01/12/2026), o M2 e o M4 receberam pacotes
 * cortados no meio e colados no pacote seguinte, na mesma linha, por exemplo:
 *     {"tipo":"1/1",...,"intervaloMs":1000}{"tipo":"102/1",...
 * O TCP não perde nem embaralha bytes; quem corrompeu o fluxo foi o emissor.
 * No ESP8266, write() devolve QUANTOS bytes conseguiu colocar no buffer de
 * envio do TCP. Se o buffer está cheio (Wi-Fi ruim, ou o PC demorando para
 * confirmar com ACK), ele espera até o timeout e devolve MENOS do que foi
 * pedido. O resto da linha (inclusive o \n) nunca é enviado, e o próximo
 * pacote gruda na meia linha que ficou no receptor.
 *
 * Como esta função evita isso:
 *   1) Antes de escrever, confere se a linha cabe INTEIRA no buffer
 *      (availableForWrite). Se não couber, descarta o pacote só para esse
 *      receptor: perder um pacote inteiro o protocolo tolera (o 1/1 e o 102/1
 *      se repetem a cada 1 s; o M2 reenvia o 102/10 se o 102/11 não chegar
 *      em 50 ms). Linha corrompida, não.
 *   2) Se mesmo assim o write() sair parcial (raro), fecha a conexão. A meia
 *      linha morre junto com ela, e o próximo pacote vai por uma conexão
 *      nova e limpa. O saidasAtender() reconecta em até ~500 ms.
 *
 * Estrutura: cada situação de erro sai cedo com "continue" (cláusula de
 * guarda); o que sobra no fim do laço é o caminho normal.
 * -------------------------------------------------------------------------- */
void saidasEnviar(const char* dados, uint16_t tam) {

  for (int k = 0; k < N_RECEPTORES; k++) {

    // ----- Guarda 1: sem conexão com este receptor -----
    // Não há para onde mandar. O pacote é perdido só para ele; os outros
    // receptores continuam recebendo normalmente.
    if (!saida[k].connected()) {
      LOG("[SAIDA] %s: desconectado, nao enviado\n", receptores[k].nome);
      continue;                               // vai para o próximo receptor
    }

    // ----- Guarda 2: a linha não cabe inteira no buffer de envio do TCP -----
    // availableForWrite() diz quantos bytes ainda cabem no buffer de envio.
    // Se escrevêssemos assim mesmo, o write() poderia aceitar só o começo da
    // linha. Por isso NÃO escrevemos nada: nunca meia linha no fluxo.
    if (saida[k].availableForWrite() < tam) {
      LOG("[SAIDA] %s: buffer cheio (%d livres, %u necessarios), pacote descartado\n",
          receptores[k].nome, saida[k].availableForWrite(), tam);
      continue;
    }

    // ----- Envio: o ÚNICO write desta linha para este receptor -----
    // A linha inteira (com o \n) vai num write só, para não sair picada em
    // vários segmentos TCP.
    size_t n = saida[k].write((const uint8_t*)dados, tam);

    // ----- Guarda 3: mesmo assim saiu parcial -----
    // n < tam: só os primeiros n bytes entraram no TCP. O fluxo desta conexão
    // agora termina numa meia linha; o próximo pacote grudaria nela.
    // Fechar a conexão descarta essa meia linha no receptor.
    if (n < tam) {
      LOG("[SAIDA] %s: envio parcial (%u de %u bytes), reconectando\n",
          receptores[k].nome, n, tam);
      saida[k].stop();                        // saidasAtender() reconecta depois
      continue;
    }

    // ----- Caminho normal: a linha inteira entrou no TCP -----
    LOG("[SAIDA] %s: %u de %u bytes\n", receptores[k].nome, n, tam);
  }
}
