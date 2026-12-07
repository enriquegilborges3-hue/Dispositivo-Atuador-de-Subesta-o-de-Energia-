/*
 * chave.c — Regras do Módulo 6 (contrato + decisões do grupo)
 *
 *  - Comando repetido ou chave já no estado pedido: aciona de novo (sem prejuízo)
 *    e responde JA_NO_ESTADO.
 *  - Bloqueio de manutenção (proposta v1.1): ABRIR do operador -> MANUTENCAO;
 *    FECHAR da proteção em MANUTENCAO -> REJEITADO; FECHAR do operador libera.
 *  - O pulso não bloqueia o programa: começa aqui e termina em chave_tarefa().
 */
#include "chave.h"
#include "app_config.h"
#include "relogio.h"
#include "main.h"
#include "cronometro.h"

static EstadoChave estado = CHAVE_INDEFINIDA;
static ModoChave   modo   = MODO_NORMAL;
static uint8_t     pulsoAtivo = 0;
static uint32_t    pulsoInicio = 0;
static uint32_t    ciclosBobina = 0;     /* instante em que a última bobina foi energizada */
extern RTC_HandleTypeDef hrtc;               // criado pelo CubeMX (main.c)

#define BKP_MAGICO  0xDA600000u
#define BKP_MASCARA 0xFFFF0000u

static void bobinas_desliga(void)
{
  HAL_GPIO_WritePin(RELE_SET_GPIO_Port,   RELE_SET_Pin,   GPIO_PIN_RESET);
  HAL_GPIO_WritePin(RELE_RESET_GPIO_Port, RELE_RESET_Pin, GPIO_PIN_RESET);
}

/* Nunca energiza as duas bobinas ao mesmo tempo. Um pulso novo encerra o anterior. */
static void rele_pulso(EstadoChave alvo)
{
  bobinas_desliga();
  if (alvo == CHAVE_FECHADA)
    HAL_GPIO_WritePin(RELE_SET_GPIO_Port, RELE_SET_Pin, GPIO_PIN_SET);
  else
    HAL_GPIO_WritePin(RELE_RESET_GPIO_Port, RELE_RESET_Pin, GPIO_PIN_SET);
  ciclosBobina = cron_ciclos();          /* logo depois de energizar: fim da parte eletrônica */
  pulsoInicio = HAL_GetTick();
  pulsoAtivo = 1;
}

void chave_inicia(void)
{
  bobinas_desliga();

  /* Lê o que foi salvo antes do reset (32 bits: mágico | modo | estado) */
  uint32_t    v           = HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR0);
  EstadoChave estadoSalvo = (EstadoChave)(v & 0xFF);          /* bits  7..0 */
  ModoChave   modoSalvo   = (ModoChave)((v >> 8) & 0xFF);      /* bits 15..8 */

  if ((v & BKP_MASCARA) == BKP_MAGICO &&
      (estadoSalvo == CHAVE_ABERTA || estadoSalvo == CHAVE_FECHADA)) {
    /* Voltou de um reset (botão, watchdog): restaura o estado anterior */
    estado = estadoSalvo;
    modo   = modoSalvo;
    rele_pulso(estado);        /* reafirma a posição física do relé (idempotente) */
  } else {
    /* 1º boot depois de ligar a energia: nada salvo, começa indefinida
       (o app.c fecha a chave em 3 s se não chegar comando de ABRIR) */
    estado = CHAVE_INDEFINIDA;
    modo   = MODO_NORMAL;
  }
}
void chave_tarefa(void)
{
  if (pulsoAtivo && (HAL_GetTick() - pulsoInicio) >= PULSO_RELE_MS) {
    bobinas_desliga();
    pulsoAtivo = 0;
  }
}

/* Grava estado e modo da chave no registrador de backup DR0.
   Os registradores de backup sobrevivem a reset (botão, watchdog), mas não a falta de energia. */
static void salva_backup(void)
{
  uint32_t valor = BKP_MAGICO
                 | ((uint32_t)modo << 8)     /* modo   nos bits 15..8 */
                 | (uint32_t)estado;         /* estado nos bits  7..0 */
  HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR0, valor);
}

Resultado chave_comando(Acao acao, Origem origem, uint64_t *tsExecucao)
{
  *tsExecucao = relogio_agora_ms();
  if (acao == ACAO_INVALIDA) return RES_REJEITADO;

#if USA_BLOQUEIO_MANUT
  if (modo == MODO_MANUTENCAO && acao == ACAO_FECHAR && origem != ORIGEM_OPERADOR)
    return RES_REJEITADO;
  if (origem == ORIGEM_OPERADOR)
    modo = (acao == ACAO_ABRIR) ? MODO_MANUTENCAO : MODO_NORMAL;
#endif

  EstadoChave alvo = (acao == ACAO_FECHAR) ? CHAVE_FECHADA : CHAVE_ABERTA;
  int jaEstava = (estado == alvo);
  rele_pulso(alvo);                       /* aciona sempre, mesmo se já estava */
  *tsExecucao = relogio_agora_ms();
  estado = alvo;
  salva_backup();
  return jaEstava ? RES_JA_NO_ESTADO : RES_EXECUTADO;
}

EstadoChave chave_estado(void) { return estado; }
uint32_t    chave_ciclos_bobina(void) { return ciclosBobina; }
ModoChave   chave_modo(void)   { return modo; }

const char *txt_estado(EstadoChave e)
{
  switch (e) {
    case CHAVE_ABERTA:  return "ABERTA";
    case CHAVE_FECHADA: return "FECHADA";
    default:            return "INDEFINIDA";
  }
}

const char *txt_modo(ModoChave m)
{
  return (m == MODO_MANUTENCAO) ? "MANUTENCAO" : "NORMAL";
}

const char *txt_resultado(Resultado r)
{
  switch (r) {
    case RES_EXECUTADO:    return "EXECUTADO";
    case RES_JA_NO_ESTADO: return "JA_NO_ESTADO";
    default:               return "REJEITADO";
  }
}
