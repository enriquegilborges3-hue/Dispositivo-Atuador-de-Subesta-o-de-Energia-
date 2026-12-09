/* =============================================================================
 * DA - Módulo 6 (SCTR) — Ponte Wi-Fi <-> UART no ESP8266  (v2)
 * =============================================================================
 *
 * PAPEL DO ESP NO DISPOSITIVO ATUADOR
 *   O ESP cuida de toda a camada de REDE (o que antes era do W5500 + ioLibrary
 *   no STM32): Wi-Fi, servidor TCP na porta 5600, conexões de saída com os
 *   Módulos 2, 3 e 4, reconexão e liberação de conexões mortas.
 *   O STM32 cuida da APLICAÇÃO: JSON, máquina de estados da chave, heartbeat,
 *   bloqueio de manutenção e relé. O ESP não interpreta os pacotes do contrato.
 *
 * PROTOCOLO DE LINHAS NA UART (cada linha termina em \n)
 *   ESP -> STM32:  R:<json>       pacote recebido pela porta 5600
 *                  S:WIFI=1/0     rede disponível / indisponível
 *                  T:<epoch_ms>   horário NTP (UTC), a cada 1 s depois de sincronizar
 *   STM32 -> ESP:  B:<json>       pacote a enviar aos Módulos 2, 3 e 4
 *
 * ESTADOS DA REDE (mesmos nomes da máquina de estados do DA no TR-06)
 *   E1 (setup)       -> configura Serial e Wi-Fi; entra no E2
 *   E2_SEM_REDE      -> sem Wi-Fi; S:WIFI=0 na entrada e a cada 1 s;
 *                       espera a rede (o núcleo do ESP reconecta sozinho)
 *   E3_CONFIGURANDO  -> Wi-Fi subiu; abre o servidor 5600 e liga o cliente NTP
 *   E4_OPERACAO      -> S:WIFI=1 na entrada e a cada 1 s; atende o servidor
 *                       (E8: slots, keepalive, despejo) e as saídas (E9)
 *   A UART é lida em TODOS os estados (o buffer da Serial nunca enche).
 *   O T: também sai em todos os estados: depois de sincronizar, o ESP conta
 *   o tempo sozinho, mesmo se o Wi-Fi cair.
 *
 *        rede detectada            servidor aberto
 *   E2 ------------------> E3 -------------------> E4
 *    ^                                              |
 *    +------------------- Wi-Fi caiu ---------------+
 *
 * ARQUIVOS DO SKETCH
 *   config.h       portas, IPs, limites, DEBUG_LOG/LOG, tipo Receptor
 *   credenciais.h  SSID e senha do Wi-Fi (fora do git, .gitignore)
 *   uart_stm.h/.cpp  comunicação com o STM32 (linhas R:/S:/B:)
 *   servidor.h/.cpp  servidor TCP 5600: slots, keepalive e despejo (E8)
 *   saidas.h/.cpp    conexões com M2, M3 e M4: reconexão e envio (E9)
 *   relogio.h/.cpp  horário NTP e linha T: ao STM32
 *
 * HISTÓRICO DE TESTES
 *   Etapa 1 (nov/2026): TCP <-> Serial nos dois sentidos; ping em rede
 *   doméstica: mín 2 ms, média 5 ms, máx 41 ms, 1% de perda.
 *   05/12/2026: refatoração em módulos + máquina de estados validada com
 *   Packet Sender (R:) e servidor_teste.py (B: -> M2, M3 e M4).
 *   08/12/2026: NTP (relogio.cpp) + linha T:<epoch_ms> para o STM32.
 *
 * LIGAÇÃO COM A BLACK PILL (STM32F411)
 *   ESP TX (GPIO1) -> PA10 (USART1_RX)
 *   ESP RX (GPIO3) <- PA9  (USART1_TX)
 *   GND            -- GND
 *   Alimentar o ESP pela USB/VIN da própria placa (picos de ~400 mA no Wi-Fi),
 *   nunca pelo 3V3 da Black Pill.
 *
 * ATENÇÃO
 *   - Para gravar o ESP de novo, desconecte o fio PA9 -> ESP RX.
 *   - No boot, o bootloader do ESP manda lixo pela UART (74880 baud).
 *     O STM32 deve descartar bytes até achar uma linha válida.
 *   - Para ligar no STM32: DEBUG_LOG 0 no config.h (UART limpa, 2 Mbaud).
 *
 * Placa: NodeMCU 1.0 (ESP-12E) — núcleo "esp8266 by ESP8266 Community".
 * ========================================================================== */

#include "config.h"
#include "uart_stm.h"
#include "servidor.h"
#include "saidas.h"
#include "relogio.h"

/* =============================================================================
 * MÁQUINA DE ESTADOS DA REDE
 * ========================================================================== */

// Estados possíveis da rede. Por baixo, cada nome é um inteiro (0, 1, 2).
enum EstadoRede { E2_SEM_REDE, E3_CONFIGURANDO, E4_OPERACAO };

// Estado atual. O DA sempre começa sem rede (E2).
EstadoRede estado = E2_SEM_REDE;

// millis() do último S:WIFI enviado ao STM32 (o status é repetido a cada 1 s
// para o caso de o STM32 resetar ou perder a mensagem da transição).
uint32_t tStatus = 0;
#define PERIODO_STATUS_MS 1000


/* =============================================================================
 * FUNÇÕES AUXILIARES
 * ========================================================================== */

/* Troca o estado da rede e executa as AÇÕES DE ENTRADA do novo estado.
 * Cada ação roda uma única vez por transição (substitui a antiga detecção
 * de borda com Estado_Anterior). */
void mudarEstado(EstadoRede novo) {

  estado = novo;

  switch (estado) {

    case E2_SEM_REDE:                         // entrou sem rede (boot ou queda do Wi-Fi)
      uartEnviarStatus(false);                // S:WIFI=0 -> STM32 sinaliza falha de rede
      tStatus = millis();
      LOG("[WiFi] sem rede\n");
      break;

    case E3_CONFIGURANDO:                     // rede detectada
      LOG("[WiFi] rede detectada, configurando\n");
      break;

    case E4_OPERACAO:                         // rede pronta para operar
      uartEnviarStatus(true);                 // S:WIFI=1
      tStatus = millis();
      LOG("[WiFi] conectado, IP = %s\n", WiFi.localIP().toString().c_str());
      break;
  }
}

/* Repete o S:WIFI do estado atual a cada PERIODO_STATUS_MS.
 * Chamada no E2 (S:WIFI=0) e no E4 (S:WIFI=1). */
void repetirStatus() {
  if (millis() - tStatus >= PERIODO_STATUS_MS) {
    tStatus = millis();
    uartEnviarStatus(estado == E4_OPERACAO);
  }
}


/* =============================================================================
 * SETUP — executado uma vez no boot (E1, Inicialização)
 * ========================================================================== */

void setup() {

  // A Serial é configurada primeiro: tudo abaixo escreve nela.
  uartIniciar();
  delay(50);
  LOG("\n[DA] boot\n");

  // ----- Wi-Fi -----
  WiFi.persistent(false);                     // não grava credenciais na flash a cada boot
  WiFi.mode(WIFI_STA);                        // estação (cliente) de um ponto de acesso
  WiFi.setSleepMode(WIFI_NONE_SLEEP);         // sem economia de energia -> menor latência
  WiFi.setAutoReconnect(true);                // o próprio núcleo reconecta se o AP cair
  WiFi.hostname(HOSTNAME);

  WiFi.begin(WIFI_SSID, WIFI_PASS);           // não bloqueia: a conexão segue em segundo plano
  LOG("[WiFi] conectando em \"%s\"...\n", WIFI_SSID);

  // (o servidor TCP 5600 é aberto no E3, quando a rede estiver pronta)

  // Estado inicial: sem rede. Já manda S:WIFI=0 ao STM32.
  mudarEstado(E2_SEM_REDE);
}


/* =============================================================================
 * LOOP — superloop: cada volta executa todas as tarefas, sem bloquear
 * ========================================================================== */

void loop() {

  bool wifiOk = (WiFi.status() == WL_CONNECTED);

  // ---------- Máquina de estados da rede ----------
  switch (estado) {

    // E2 — sem rede: só espera o Wi-Fi e mantém o STM32 avisado
    case E2_SEM_REDE:
      if (wifiOk) {
        mudarEstado(E3_CONFIGURANDO);           // rede detectada
        break;
      }
      repetirStatus();                          // S:WIFI=0 a cada 1 s
      break;

    // E3 — configuração da rede (dura uma volta do loop)
    case E3_CONFIGURANDO:
      servidorIniciar();                        // abre a porta 5600 (só na 1ª vez)
      relogioIniciar();                         // liga o cliente NTP (só na 1ª vez)
      mudarEstado(E4_OPERACAO);
      break;

    // E4 — operação normal
    case E4_OPERACAO:
      if (!wifiOk) {
        mudarEstado(E2_SEM_REDE);               // Wi-Fi caiu
        break;
      }
      servidorAtender();                        // emissores na 5600 (E8)
      saidasAtender();                          // conexões com M2, M3 e M4 (E9)
      repetirStatus();                          // S:WIFI=1 a cada 1 s
      break;
  }

  // ---------- UART: linhas vindas do STM32 (todos os estados) ----------
  // Sem rede, os B: não têm para onde ir (saidasEnviar só envia aos
  // conectados), mas o buffer da Serial continua sendo esvaziado.
  uartLer();

  // ---------- Horário: T:<epoch_ms> ao STM32 a cada 1 s (todos os estados) ----------
  relogioAtender();

  // ---------- Diagnóstico (descomentar para testes) ----------
  /*
  static uint32_t tVida = 0;
  if (millis() - tVida >= 3000) {
    tVida = millis();
    LOG("[DA] vivo | estado %d | heap livre %u\n", estado, ESP.getFreeHeap());
  }
  */
}
