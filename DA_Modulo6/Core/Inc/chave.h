/*
 * chave.h — Máquina de estados da chave e acionamento do relé biestável
 *
 * Convenção (contato 4-6 do HFD2):  FECHAR = pulso no SET    -> contato fechado
 *                                   ABRIR  = pulso no RESET  -> contato aberto
 */
#ifndef CHAVE_H
#define CHAVE_H

#include <stdint.h>

typedef enum { CHAVE_INDEFINIDA, CHAVE_ABERTA, CHAVE_FECHADA } EstadoChave;
typedef enum { MODO_NORMAL, MODO_MANUTENCAO } ModoChave;
typedef enum { ACAO_ABRIR, ACAO_FECHAR, ACAO_INVALIDA } Acao;
typedef enum { ORIGEM_PROTECAO, ORIGEM_OPERADOR, ORIGEM_INICIALIZACAO } Origem;
typedef enum { RES_EXECUTADO, RES_JA_NO_ESTADO, RES_REJEITADO } Resultado;

void        chave_inicia(void);
/* Aplica um comando. Se acionou o relé, *tsExecucao recebe o instante do pulso. */
Resultado   chave_comando(Acao acao, Origem origem, uint64_t *tsExecucao);
void        chave_tarefa(void);           /* desliga a bobina após PULSO_RELE_MS */

EstadoChave chave_estado(void);
uint32_t    chave_ciclos_bobina(void);    /* ciclos do DWT no último pulso (medição) */
ModoChave   chave_modo(void);

const char *txt_estado(EstadoChave e);
const char *txt_modo(ModoChave m);
const char *txt_resultado(Resultado r);

#endif
