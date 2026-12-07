/*
 * app_config.h — Configuração do Dispositivo Atuador (Módulo 6)
 *
 * Tudo que muda de uma chave para outra, ou de um teste para outro, fica aqui.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* ---- Identidade desta chave (1 DA por chave) ---- */
#define ID_CHAVE              3     /* idChave e idOrigem dos pacotes; alimentador "ALIM-0n" */
#define ID_MU                 3     /* MU que mede o trecho desta chave (vai no 102/1)      */

/* ---- Contrato de pacotes ---- */
#define VERSAO_CONTRATO       1
#define MODULO_EMISSOR        "6"

/* ---- Tempos (ms) ---- */
#define PULSO_RELE_MS         10    /* pulso na bobina; HFD2 comuta em <= 4,5 ms           */
#define PERIODO_ESTADO_MS     1000  /* 102/1 a cada 1 s (e a cada mudança)                 */
#define PERIODO_HEARTBEAT_MS  1000  /* 1/1 a cada 1 s                                      */
#define TIMEOUT_EMISSOR_MS    3000  /* 3 s sem pacote do Módulo 2 = emissor perdido        */
#define ESPERA_INICIAL_MS     3000  /* sem comando de ABRIR até aqui -> fecha a chave      */

/* ---- Opções ---- */
#define USA_CAMPO_MODO        1     /* campo "modo" (NORMAL/MANUTENCAO) no 102/1 e 102/11  */
#define USA_BLOQUEIO_MANUT    1     /* bloqueio de manutenção (proposta do contrato v1.1)  */
#define MEDE_LATENCIA         1     /* campo "latInternaUs" no 102/11 (teste do requisito  */
                                    /* de 10 ms). Pôr 0 se algum módulo reclamar do campo. */

#endif
