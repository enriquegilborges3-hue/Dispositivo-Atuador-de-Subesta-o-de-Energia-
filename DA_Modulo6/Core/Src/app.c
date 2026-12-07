/*
 * app.c — Aplicação do Dispositivo Atuador (Módulo 6): máquina de estados,
 *         protocolo (contrato de pacotes v1.x) e LEDs de status.
 *
 * ARQUITETURA
 *   O ESP8266 cuida da rede (Wi-Fi, TCP, reconexão) e conversa com este STM32
 *   por linhas na UART (ver uart_link.h):
 *     ESP -> STM32:  R:{json} pacote recebido | S:WIFI=1/0 estado da rede | T:<ms> NTP
 *     STM32 -> ESP:  B:{json} pacote a enviar aos Módulos 2, 3 e 4
 *   Aqui fica a aplicação: validar pacotes, acionar a chave e reportar.
 *
 * MÁQUINA DE ESTADOS (nomes iguais ao diagrama do TR-06)
 *
 *   E1 INICIALIZAÇÃO ──► E2 ERRO DE REDE ──(S:WIFI=1)──► E4 OPERAÇÃO NORMAL
 *                          ▲      ▲                        │        ▲
 *                          │      └──────(S:WIFI=0)────────┘        │
 *                          │                   3 s sem pacote do M2 │ pacote do M2
 *                          │                                        ▼        │
 *                          └──────────(S:WIFI=0)──────────── E8 EMISSOR PERDIDO
 *
 *   E1  app_inicia(): restaura a chave do registrador de backup (chave.c) e
 *       lê se o reset foi do watchdog. Termina em E2.
 *   E2  sem rede: só espera o S:WIFI=1. LED de falha pisca.
 *   E3  configuração da rede — é feita pelo ESP (para o STM32 é o tempo entre
 *       S:WIFI=0 e S:WIFI=1).
 *   E4  operação: envia 1/1 e 102/1 a cada 1 s e atende comandos.
 *   E5  validação de um pacote   -> e5_validar_pacote()
 *   E6  execução de um comando   -> e6_executar_comando()
 *   E7  descarte de pacote ruim  -> e7_descartar()
 *       (E5–E7 duram microssegundos, dentro de uma volta do loop: são funções,
 *        não estados guardados em variável.)
 *   E8  emissor perdido: 3 s sem pacote do M2. Mantém o estado da chave,
 *       continua operando (periódicos e comandos), LED de falha aceso.
 *   E9  reconexão — feita pelo ESP.
 *
 * TEMPO REAL
 *   Superloop sem bloqueio, exceto a transmissão pela UART (~1 ms por pacote a
 *   2 Mbaud). Os pacotes recebidos são tratados PRIMEIRO em cada volta, e o relé
 *   é acionado ANTES de montar a resposta. O watchdog (IWDG, ~0,5 s) é
 *   alimentado no main.c a cada volta.
 *   Com MEDE_LATENCIA = 1, o 102/11 leva o campo "latInternaUs": o tempo, medido
 *   pelo contador de ciclos (cronometro.h), entre a chegada da linha pela UART e
 *   a bobina ser energizada.
 *
 * REGRA DE TEMPO (vale para todo o arquivo)
 *   Intervalos sempre como (HAL_GetTick() - instante), em uint32_t: funciona
 *   mesmo quando o contador dá a volta. E o HAL_GetTick() é lido NA HORA da
 *   comparação: um "agora" lido antes de um instante ser atualizado na mesma
 *   volta dá subtração negativa = número enorme (o bug do "4294967295 ms").
 */
#include "app.h"
#include "app_config.h"
#include "uart_link.h"
#include "json_min.h"
#include "relogio.h"
#include "chave.h"
#include "main.h"
#include "cronometro.h"
#include <string.h>
#include <stdio.h>

/* ============================================================================
 * Estado da aplicação
 * ========================================================================== */
typedef enum { E1_INICIALIZACAO, E2_ERRO_REDE, E4_OPERACAO, E8_EMISSOR_PERDIDO } EstadoDA;
static EstadoDA estadoDA = E1_INICIALIZACAO;

static uint32_t seq = 0;                 /* contador crescente dos pacotes enviados  */
static char     idAtivo[12];             /* "ALIM-0n", montado a partir do ID_CHAVE  */

static uint32_t tBoot = 0;               /* HAL_GetTick() no fim do E1               */
static uint32_t tUltimoEstado = 0;       /* último 102/1 enviado                     */
static uint32_t tUltimoHeartbeat = 0;    /* último 1/1 enviado                       */
static uint32_t tUltimoM2 = 0;           /* último pacote recebido do Módulo 2       */
static uint8_t  m2Visto = 0;             /* já recebemos algo do M2 desde o boot?    */
static uint8_t  wifiOk = 0;              /* informado pelo ESP (S:WIFI=1/0)          */
static uint8_t  resetPorWatchdog = 0;    /* o último reset foi do IWDG?              */

static uint32_t falhaAte = 0;            /* LED de falha aceso até este instante     */
static uint32_t redeAte = 0;             /* LED de rede "pisca" ao receber pacote    */
static uint32_t errosUartAnt = 0;        /* para detectar erro novo de UART          */
#if MEDE_LATENCIA
static uint32_t latInternaUs = 0;        /* linha recebida -> bobina energizada (us) */
#endif

/* M2 perdido = já foi visto e está há mais de TIMEOUT_EMISSOR_MS sem mandar nada.
   Lê o HAL_GetTick() na hora (ver REGRA DE TEMPO). */
static uint8_t m2_perdido(void)
{
  return m2Visto && (HAL_GetTick() - tUltimoM2) > TIMEOUT_EMISSOR_MS;
}

/* ============================================================================
 * Envio de pacotes (todos saem como "B:{json}" para o ESP)
 * ========================================================================== */

/* Cabeçalho comum do contrato: tipo, versao, modulo, idOrigem, seq, ts. */
static void cabecalho(JsonBuf *b, char *mem, size_t tam, const char *tipo)
{
  json_ini(b, mem, tam);
  json_add_str(b, "tipo", tipo);
  json_add_u64(b, "versao", VERSAO_CONTRATO);
  json_add_str(b, "modulo", MODULO_EMISSOR);
  json_add_u64(b, "idOrigem", ID_CHAVE);
  json_add_u64(b, "seq", ++seq);
  json_add_u64(b, "ts", relogio_agora_ms());   /* sem NTP: ms desde o boot */
}

/* Fecha o JSON e envia. Se o buffer estourou, não envia (nunca JSON cortado). */
static void envia(JsonBuf *b, char *mem)
{
  json_fim(b);
  if (!b->estourou) uart_link_envia('B', mem);
}

/* 1/1 — heartbeat. */
static void envia_heartbeat(void)
{
  char mem[160]; JsonBuf b;
  cabecalho(&b, mem, sizeof mem, "1/1");
  json_add_u64(&b, "intervaloMs", PERIODO_HEARTBEAT_MS);
  envia(&b, mem);
  tUltimoHeartbeat = HAL_GetTick();
}

/* 102/1 — estado da chave (a cada 1 s e a cada mudança). */
static void envia_estado(void)
{
  char mem[256]; JsonBuf b;
  cabecalho(&b, mem, sizeof mem, "102/1");
  json_add_u64(&b, "idChave", ID_CHAVE);
  json_add_str(&b, "idAtivo", idAtivo);
  json_add_u64(&b, "idMU", ID_MU);
  json_add_str(&b, "estado", txt_estado(chave_estado()));
#if USA_CAMPO_MODO
  json_add_str(&b, "modo", txt_modo(chave_modo()));
#endif
  envia(&b, mem);
  tUltimoEstado = HAL_GetTick();
}

/* 102/11 — confirmação de um comando (uma por 102/10 recebido). */
static void envia_confirmacao(const char *idComando, uint32_t idChave, Resultado r, uint64_t tsExec)
{
  char mem[320]; JsonBuf b;
  cabecalho(&b, mem, sizeof mem, "102/11");
  json_add_str(&b, "idComando", idComando);
  json_add_u64(&b, "idChave", idChave);        /* ecoa a chave pedida, mesmo se errada */
  json_add_str(&b, "resultado", txt_resultado(r));
  json_add_str(&b, "estado", txt_estado(chave_estado()));
  json_add_u64(&b, "tsExecucao", tsExec);      /* instante em que a bobina foi energizada */
#if USA_CAMPO_MODO
  json_add_str(&b, "modo", txt_modo(chave_modo()));
#endif
#if MEDE_LATENCIA
  json_add_u64(&b, "latInternaUs", latInternaUs);   /* 0 quando o relé não foi acionado */
#endif
  envia(&b, mem);
}

/* ============================================================================
 * E5 / E6 / E7 — tratamento de um pacote recebido
 * ========================================================================== */

/* E7 — descarte: pacote malformado. Não responde; sinaliza no LED de falha.
   (Sem canal de log dedicado: o "registro" é o pulso de 500 ms no LED.) */
static void e7_descartar(void)
{
  falhaAte = HAL_GetTick() + 500;
}

/* E6 — execução de um 102/10.
   Ordem importa para o requisito de 10 ms: primeiro aciona o relé
   (chave_comando), depois monta e envia a confirmação. */
static void e6_executar_comando(const char *js)
{
  char idComando[40] = "", acaoTxt[12] = "", origemTxt[16] = "";
  int64_t idChave = -1;

  json_str(js, "idComando", idComando, sizeof idComando);
  json_int(js, "idChave", &idChave);
  json_str(js, "acao", acaoTxt, sizeof acaoTxt);
  json_str(js, "origemComando", origemTxt, sizeof origemTxt);

  Acao acao = !strcmp(acaoTxt, "ABRIR")  ? ACAO_ABRIR  :
              !strcmp(acaoTxt, "FECHAR") ? ACAO_FECHAR : ACAO_INVALIDA;
  Origem origem = !strcmp(origemTxt, "OPERADOR") ? ORIGEM_OPERADOR : ORIGEM_PROTECAO;

  EstadoChave antes = chave_estado();
  ModoChave   modoAntes = chave_modo();
  uint64_t tsExec;
  Resultado r;

  if (idChave != ID_CHAVE) {             /* comando para outra chave: não atua, responde REJEITADO */
    tsExec = relogio_agora_ms();
    r = RES_REJEITADO;
  } else {
    /* Regras (repetido, manutenção, ação inválida) ficam em chave.c.
       O relé é acionado AQUI, antes de qualquer envio. */
    r = chave_comando(acao, origem, &tsExec);
  }

#if MEDE_LATENCIA
  /* Parte do requisito de 10 ms que é do STM32: do evento de UART que trouxe a
     linha até a bobina ser energizada. Só faz sentido se o relé foi acionado. */
  latInternaUs = (r != RES_REJEITADO)
               ? cron_us(chave_ciclos_bobina() - uart_link_ciclos_rx())
               : 0;
#endif

  envia_confirmacao(idComando, (uint32_t)(idChave < 0 ? 0 : idChave), r, tsExec);
  if (r == RES_REJEITADO) falhaAte = HAL_GetTick() + 500;
  if (chave_estado() != antes || chave_modo() != modoAntes) envia_estado();   /* 102/1 na mudança */
}

/* E5 — validação de um pacote recebido (texto JSON sem o "R:"). */
static void e5_validar_pacote(const char *js)
{
  if (!json_valido(js)) { e7_descartar(); return; }

  char tipo[12] = "", modulo[4] = "";
  json_str(js, "tipo", tipo, sizeof tipo);
  json_str(js, "modulo", modulo, sizeof modulo);

  redeAte = HAL_GetTick() + 50;          /* LED de rede dá uma piscada a cada pacote */
  if (!strcmp(modulo, "2")) { tUltimoM2 = HAL_GetTick(); m2Visto = 1; }   /* sinal de vida do M2 */

  if (!strcmp(tipo, "102/10")) e6_executar_comando(js);
  /* 1/1: só serve como sinal de vida (já registrado acima).
     Outros tipos (ex.: 101/x da proteção) não são para o DA: ignorados sem alarme. */
}

/* Uma linha vinda do ESP. O prefixo diz o que ela é. */
static void trata_linha(const char *l)
{
  if (l[0] == 'R' && l[1] == ':')      e5_validar_pacote(l + 2);
  else if (l[0] == '{')                e5_validar_pacote(l);     /* teste com ponte transparente */
  else if (l[0] == 'T' && l[1] == ':') {                          /* horário NTP (hoje não usado) */
    uint64_t t = 0;
    for (const char *p = l + 2; *p >= '0' && *p <= '9'; p++) t = t * 10 + (uint64_t)(*p - '0');
    if (t) relogio_ajusta(t);
  }
  else if (l[0] == 'S' && l[1] == ':') {                          /* estado da rede, repetido a cada 1 s */
    if (strstr(l, "WIFI=1")) wifiOk = 1;
    else if (strstr(l, "WIFI=0")) wifiOk = 0;
  }
  /* qualquer outra coisa (ex.: lixo do bootloader do ESP) é descartada */
}

/* ============================================================================
 * Tarefas usadas pelos estados
 * ========================================================================== */

/* 1/1 e 102/1 a cada 1 s (E4 e E8). */
static void periodicos(void)
{
  if ((HAL_GetTick() - tUltimoHeartbeat) >= PERIODO_HEARTBEAT_MS) envia_heartbeat();
  if ((HAL_GetTick() - tUltimoEstado)    >= PERIODO_ESTADO_MS)    envia_estado();
}

/* Regra do 1º boot: a chave começa INDEFINIDA; se não chegar um ABRIR em
   ESPERA_INICIAL_MS, ela é fechada. Depois de um reset com o estado salvo no
   backup a chave já volta ABERTA/FECHADA e esta regra não dispara.
   Roda em qualquer estado: fechar não depende de haver rede. */
static void regra_inicial(void)
{
  if (chave_estado() == CHAVE_INDEFINIDA && (HAL_GetTick() - tBoot) >= ESPERA_INICIAL_MS) {
    uint64_t ts;
    chave_comando(ACAO_FECHAR, ORIGEM_INICIALIZACAO, &ts);
    envia_estado();
  }
}

/* ============================================================================
 * LEDs (o LED de falha e o de rede dependem do estado da máquina)
 * ========================================================================== */
static void leds_tarefa(void)
{
  uint32_t agora = HAL_GetTick();

  /* Placa (ativo em nível baixo): pisca a 1 Hz = firmware vivo */
  HAL_GPIO_WritePin(LED_PLACA_GPIO_Port, LED_PLACA_Pin,
                    ((agora / 500) % 2) ? GPIO_PIN_SET : GPIO_PIN_RESET);

  /* Rede: aceso com o M2 ativo; apaga um instante a cada pacote; pisca no E8 */
  GPIO_PinState rede;
  if (estadoDA == E8_EMISSOR_PERDIDO)       rede = ((agora / 250) % 2) ? GPIO_PIN_SET : GPIO_PIN_RESET;
  else if ((int32_t)(redeAte - agora) > 0)  rede = m2Visto ? GPIO_PIN_RESET : GPIO_PIN_SET;
  else                                      rede = m2Visto ? GPIO_PIN_SET : GPIO_PIN_RESET;
  HAL_GPIO_WritePin(LED_REDE_GPIO_Port, LED_REDE_Pin, rede);

  /* Falha, por prioridade:
       1) 3 s após um reset do watchdog: pisca rápido
       2) E2 (sem rede): pisca
       3) E8 (M2 perdido): aceso
       4) senão: pulso de 500 ms por pacote descartado, comando rejeitado ou erro de UART */
  uint32_t e = uart_link_erros();
  if (e != errosUartAnt) { errosUartAnt = e; falhaAte = agora + 500; }

  uint8_t falha;
  if (resetPorWatchdog && (agora - tBoot) < 3000) falha = (agora / 100) % 2;
  else if (estadoDA == E2_ERRO_REDE)               falha = (agora / 250) % 2;
  else if (estadoDA == E8_EMISSOR_PERDIDO)         falha = 1;
  else                                             falha = (int32_t)(falhaAte - agora) > 0;
  HAL_GPIO_WritePin(LED_FALHA_GPIO_Port, LED_FALHA_Pin, falha ? GPIO_PIN_SET : GPIO_PIN_RESET);

  /* Chave: FECHADA = aceso, ABERTA = apagado, INDEFINIDA = pisca rápido,
     ABERTA em manutenção = pisca lento */
  GPIO_PinState ch;
  switch (chave_estado()) {
    case CHAVE_FECHADA: ch = GPIO_PIN_SET; break;
    case CHAVE_ABERTA:
      ch = (chave_modo() == MODO_MANUTENCAO && ((agora / 1000) % 2)) ? GPIO_PIN_SET : GPIO_PIN_RESET;
      break;
    default: ch = ((agora / 125) % 2) ? GPIO_PIN_SET : GPIO_PIN_RESET; break;
  }
  HAL_GPIO_WritePin(LED_CHAVE_GPIO_Port, LED_CHAVE_Pin, ch);
}

/* ============================================================================
 * Máquina de estados
 * ========================================================================== */

/* Troca de estado + ações de ENTRADA (rodam uma vez por transição). */
static void mudar_estado(EstadoDA novo)
{
  estadoDA = novo;
  switch (novo) {
    case E4_OPERACAO:
      /* Rede (de volta) ou M2 de volta: reporta o estado já, sem esperar 1 s */
      envia_estado();
      break;
    default:
      /* E2 e E8 não têm ação de entrada: a sinalização é feita pelos LEDs */
      break;
  }
}

/* E1 — Inicialização. Chamada uma vez pelo main.c, depois dos MX_..._Init(). */
void app_inicia(void)
{
  /* O reset foi do watchdog? Lê e limpa os flags (senão o próximo reset
     pelo botão também pareceria watchdog). */
  resetPorWatchdog = __HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) ? 1 : 0;
  __HAL_RCC_CLEAR_RESET_FLAGS();

  snprintf(idAtivo, sizeof idAtivo, "ALIM-%02d", ID_CHAVE);
  cron_inicia();           /* contador de ciclos (medição de latência) */
  chave_inicia();          /* restaura ABERTA/FECHADA do backup, ou INDEFINIDA no 1º boot */
  uart_link_inicia();      /* UART com DMA circular: começa a receber do ESP */

  tBoot = HAL_GetTick();
  tUltimoEstado = tUltimoHeartbeat = tBoot;

  mudar_estado(E2_ERRO_REDE);   /* até o ESP avisar S:WIFI=1 */
}

/* Uma volta do superloop. Chamada continuamente pelo main.c. */
void app_loop(void)
{
  static char linha[UART_LINHA_MAX];

  /* 1. Pacotes recebidos — primeiro de tudo: um 102/10 aciona o relé aqui
        (E5 -> E6/E7). Roda em todos os estados. */
  while (uart_link_le_linha(linha, sizeof linha) > 0) trata_linha(linha);

  /* 2. Fim do pulso da bobina (10 ms) e regra do 1º boot — todos os estados */
  chave_tarefa();
  regra_inicial();

  /* 3. Transições e atividades de cada estado */
  switch (estadoDA) {

    case E1_INICIALIZACAO:              /* não deveria acontecer: E1 termina em app_inicia() */
      mudar_estado(E2_ERRO_REDE);
      break;

    case E2_ERRO_REDE:
      if (wifiOk) mudar_estado(E4_OPERACAO);
      break;

    case E4_OPERACAO:
      if (!wifiOk)          { mudar_estado(E2_ERRO_REDE);       break; }
      if (m2_perdido())     { mudar_estado(E8_EMISSOR_PERDIDO); break; }
      periodicos();
      break;

    case E8_EMISSOR_PERDIDO:
      if (!wifiOk)          { mudar_estado(E2_ERRO_REDE);       break; }
      if (!m2_perdido())    { mudar_estado(E4_OPERACAO);        break; }
      periodicos();                     /* continua reportando: os outros módulos precisam */
      break;
  }

  /* 4. LEDs de status */
  leds_tarefa();
}
