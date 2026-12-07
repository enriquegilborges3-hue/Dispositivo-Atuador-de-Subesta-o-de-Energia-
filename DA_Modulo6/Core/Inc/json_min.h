/*
 * json_min.h — Leitura e escrita de JSON plano (o contrato só usa objetos planos)
 */
#ifndef JSON_MIN_H
#define JSON_MIN_H

#include <stddef.h>
#include <stdint.h>

/* ---- Leitura ---- */
/* Retorna 1 se 'chave' existe e é string (copiada para out, truncada em max-1). */
int json_str(const char *js, const char *chave, char *out, size_t max);
/* Retorna 1 se 'chave' existe e é número inteiro. */
int json_int(const char *js, const char *chave, int64_t *out);
/* Retorna 1 se o texto é um objeto JSON bem formado (no nível de cima). */
int json_valido(const char *js);

/* ---- Escrita ---- */
typedef struct {
  char  *p;
  size_t resto;      /* bytes livres (sem contar o \0) */
  int    estourou;
} JsonBuf;

void json_ini(JsonBuf *b, char *mem, size_t tam);   /* escreve "{" */
void json_add_str(JsonBuf *b, const char *nome, const char *valor);
void json_add_u64(JsonBuf *b, const char *nome, uint64_t valor);
void json_fim(JsonBuf *b);                          /* escreve "}" */

/* Converte uint64 em texto decimal (a printf da newlib-nano não faz %llu). */
char *u64_para_txt(uint64_t v, char *buf);          /* buf >= 21 bytes */

#endif
