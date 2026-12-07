/*
 * json_min.c — Leitura e escrita de JSON plano
 */
#include "json_min.h"
#include <string.h>

/* ======================= Leitura ======================= */
static const char *pula_ws(const char *p)
{
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
  return p;
}

/* p aponta para '"'; retorna o ponteiro logo após a aspa de fechamento. */
static const char *pula_string(const char *p)
{
  p++;
  while (*p && *p != '"') {
    if (*p == '\\' && p[1]) p += 2; else p++;
  }
  return (*p == '"') ? p + 1 : NULL;
}

/* Pula um valor qualquer: string, número, true/false/null, array ou objeto. */
static const char *pula_valor(const char *p)
{
  if (*p == '"') return pula_string(p);
  if (*p == '[' || *p == '{') {
    int nivel = 0;
    while (*p) {
      if (*p == '"') { p = pula_string(p); if (!p) return NULL; continue; }
      if (*p == '[' || *p == '{') nivel++;
      if (*p == ']' || *p == '}') { nivel--; if (nivel == 0) return p + 1; }
      p++;
    }
    return NULL;
  }
  const char *ini = p;
  while (*p && *p != ',' && *p != '}' && *p != ']' &&
         *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
  return (p > ini) ? p : NULL;
}

/* Percorre o objeto de cima. Se 'chave' == NULL, só valida e retorna o fim. */
static const char *acha_valor(const char *js, const char *chave)
{
  const char *p = pula_ws(js);
  if (*p != '{') return NULL;
  p = pula_ws(p + 1);
  if (*p == '}') return chave ? NULL : p + 1;
  size_t lenChave = chave ? strlen(chave) : 0;
  for (;;) {
    if (*p != '"') return NULL;
    const char *k = p + 1;
    const char *fimK = pula_string(p);
    if (!fimK) return NULL;
    size_t lenK = (size_t)(fimK - 1 - k);
    p = pula_ws(fimK);
    if (*p != ':') return NULL;
    p = pula_ws(p + 1);
    if (chave && lenK == lenChave && memcmp(k, chave, lenK) == 0) return p;
    p = pula_valor(p);
    if (!p) return NULL;
    p = pula_ws(p);
    if (*p == ',') { p = pula_ws(p + 1); continue; }
    if (*p == '}') return chave ? NULL : p + 1;
    return NULL;
  }
}

int json_valido(const char *js)
{
  const char *fim = acha_valor(js, NULL);
  if (!fim) return 0;
  return *pula_ws(fim) == '\0';
}

int json_str(const char *js, const char *chave, char *out, size_t max)
{
  const char *v = acha_valor(js, chave);
  if (!v || *v != '"' || max == 0) return 0;
  v++;
  size_t n = 0;
  while (*v && *v != '"') {
    char c = *v++;
    if (c == '\\' && *v) c = *v++;            /* \" \\ \/ viram o próprio caractere */
    if (n < max - 1) out[n++] = c;
  }
  out[n] = '\0';
  return *v == '"';
}

int json_int(const char *js, const char *chave, int64_t *out)
{
  const char *v = acha_valor(js, chave);
  if (!v) return 0;
  int neg = 0;
  if (*v == '-') { neg = 1; v++; }
  if (*v < '0' || *v > '9') return 0;
  int64_t x = 0;
  while (*v >= '0' && *v <= '9') x = x * 10 + (*v++ - '0');
  *out = neg ? -x : x;
  return 1;
}

/* ======================= Escrita ======================= */
static void put(JsonBuf *b, const char *s)
{
  while (*s) {
    if (b->resto == 0) { b->estourou = 1; break; }
    *b->p++ = *s++;
    b->resto--;
  }
  *b->p = '\0';
}

static void put_escapado(JsonBuf *b, const char *s)
{
  char dois[3] = { '\\', 0, 0 };
  char um[2] = { 0, 0 };
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') { dois[1] = *s; put(b, dois); }
    else if ((unsigned char)*s < 0x20) { /* controle: descarta */ }
    else { um[0] = *s; put(b, um); }
  }
}

char *u64_para_txt(uint64_t v, char *buf)
{
  char tmp[21];
  int i = 0;
  do { tmp[i++] = (char)('0' + (v % 10)); v /= 10; } while (v);
  int j = 0;
  while (i) buf[j++] = tmp[--i];
  buf[j] = '\0';
  return buf;
}

void json_ini(JsonBuf *b, char *mem, size_t tam)
{
  b->p = mem;
  b->resto = tam - 1;
  b->estourou = 0;
  mem[0] = '\0';
  put(b, "{");
}

static void nome_campo(JsonBuf *b, const char *nome)
{
  if (*(b->p - 1) != '{') put(b, ",");
  put(b, "\"");
  put(b, nome);
  put(b, "\":");
}

void json_add_str(JsonBuf *b, const char *nome, const char *valor)
{
  nome_campo(b, nome);
  put(b, "\"");
  put_escapado(b, valor);
  put(b, "\"");
}

void json_add_u64(JsonBuf *b, const char *nome, uint64_t valor)
{
  char t[21];
  nome_campo(b, nome);
  put(b, u64_para_txt(valor, t));
}

void json_fim(JsonBuf *b)
{
  put(b, "}");
}
