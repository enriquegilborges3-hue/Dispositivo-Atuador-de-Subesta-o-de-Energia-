/* DA - Módulo 6 (SCTR) — Ponte Wi-Fi <-> UART no ESP8266  (v2)
  *O ESP é transparente: tudo que chega pelo TCP (porta 5600) sai pela
 * UART para o STM32, e tudo que o STM32 manda pela UART sai pelo TCP.
 * Ele não interpreta pacotes: protocolo, máquina de estados, heartbeat
 * e relé ficam no STM32.
 *
 * Validado na Etapa 1 (nov/2026): TCP <-> Serial nos dois sentidos;
 * ping em rede doméstica: mín 2 ms, média 5 ms, máx 41 ms, 1% de perda.
 *
 * Ligação com a Black Pill (STM32F411):
 *   ESP TX (GPIO1) -> PA10 (USART1_RX)
 *   ESP RX (GPIO3) <- PA9  (USART1_TX)
 *   GND            -- GND
 *   Alimentar o ESP pela USB/VIN da própria placa (picos de ~400 mA no Wi-Fi),
 *   nunca pelo 3V3 da Black Pill.
 *
 * Atenção:
 *   - Para gravar o ESP de novo, desconecte o fio PA9 -> ESP RX.
 *   - No boot, o bootloader do ESP manda lixo pela UART (74880 baud).
 *     O STM32 deve descartar bytes até achar um pacote válido.
 *
 * Placa: NodeMCU 1.0 (ESP-12E) — núcleo "esp8266 by ESP8266 Community".
 */
#include <ESP8266WiFi.h>

// ===================== Configuração =====================
const char* WIFI_SSID = "nome";    // só 2,4 GHz
const char* WIFI_PASS = "senha";
const char* HOSTNAME  = "da-modulo6";

const uint16_t TCP_PORT  = 5600;

// 0 = UART limpa, só dados (versão para o STM32, UART_BAUD = 2Mbaud)
// 1 = logs na Serial (só para testes com o Serial Monitor, a UART_BAUD = 115200)
#define DEBUG_LOG 1

#if DEBUG_LOG
  #define LOG(...) Serial.printf(__VA_ARGS__)
  #define UART_BAUD 115200
#else
  #define LOG(...)
  #define UART_BAUD 2000000
#endif

// Variaveis para a rede
#define TAM_LINHA 512
#define MAX_CLIENTES 4                        // O máximo de clientes que o modulo 6 pode atender
WiFiServer server(TCP_PORT);
WiFiClient clients[MAX_CLIENTES];
bool clienteAtivo[MAX_CLIENTES];              // true enquanto houver um cliente TCP aberto
char buffer_linha[MAX_CLIENTES][TAM_LINHA];
uint16_t tamLinha[MAX_CLIENTES];              // bytes já guardados na linha de cada cliente

// Variaveis para a UART

char linhaUart[TAM_LINHA];
uint16_t tamUart;

//Receptores do DA
struct Receptor {
  const char* nome;
  IPAddress   ip;
  uint16_t    porta;
};

IPAddress IP_PC(192,168,24,10);   // IP do PC que roda o servidor_teste.py (trocar ao mudar de rede)

Receptor receptores[] = {
  { "M2", IP_PC, 5200 },
  { "M3", IP_PC, 5300 },
  { "M4", IP_PC, 5400 },
};
#define N_RECEPTORES 3

WiFiClient saida[N_RECEPTORES];        // conexões de saída, uma por receptor
uint32_t   tTentativa[N_RECEPTORES];   // instante da última tentativa de conexão

bool saidaAntes[N_RECEPTORES];

bool Estado_Anterior = 0;                     // 0 quando "desconectado" e 1 quando "conectado"

void setup() {

  Serial.setRxBufferSize(1024);              // folga caso a pilha Wi-Fi segure o loop
  Serial.begin(UART_BAUD);
  delay(50);
  LOG("\n[DA] boot\n");

  WiFi.persistent(false);                    // não grava credenciais na flash a cada boot
  WiFi.mode(WIFI_STA);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);        // sem economia de energia -> menor latência
  WiFi.setAutoReconnect(true);
  WiFi.hostname(HOSTNAME);

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  LOG("[WiFi] conectando em \"%s\"...\n", WIFI_SSID);

  server.begin(); 
  server.setNoDelay(true);                  // desliga Nagle: envia na hora, sem agrupar

}

void loop() {

  bool wifiConectadoAgora = (WiFi.status() == WL_CONNECTED);

  if (wifiConectadoAgora != Estado_Anterior){
    if (wifiConectadoAgora){
      Serial.println("S:WIFI=1");
      LOG("[WiFi] conectado, IP = %s\n", WiFi.localIP().toString().c_str());
    }
    else{
      Serial.println("S:WIFI=0");
      LOG("[WiFi] conexao perdida\n");
    }
  }

  Estado_Anterior = wifiConectadoAgora;

    // ---------- Aceitar clientes novos ----------
  WiFiClient novo = server.accept();
  if (novo) {
    int livre = -1;

    // 1) Procura o primeiro slot livre
    for (int i = 0; i < MAX_CLIENTES; i++) {
      if (!clienteAtivo[i]) {
        livre = i;
        break;
      }
    }

    // 2) Decide: guarda no slot ou recusa
    if (livre != -1) {
      clients[livre] = novo;                 // guarda a conexão no slot
      clients[livre].setNoDelay(true);       // desliga o Nagle NESSA conexão
      clienteAtivo[livre] = true;            // marca o slot como ocupado
      tamLinha[livre] = 0;                   // buffer de linha vazio
      LOG("[TCP] cliente %s no slot %d\n",
          clients[livre].remoteIP().toString().c_str(), livre);
    } else {
      novo.stop();                           // fecha a conexão: não há slot para ela
      LOG("[TCP] servidor cheio, conexao recusada\n");
    }
  }

  // ---------- Atender cada cliente ativo ----------
  for (int i = 0; i < MAX_CLIENTES; i++) {
    if (!clienteAtivo[i]) continue;          // slot vazio: pula para o próximo

    // (a) ler tudo o que chegou deste cliente
    while (clients[i].available()) {
      char c = clients[i].read();

      if (c == '\n' || c == '\r') {
        if (tamLinha[i] > 0) {               // <-- 1) só envia se a linha tem algo
          Serial.print("R:");
          Serial.write(buffer_linha[i], tamLinha[i]);
          Serial.print("\n");
          tamLinha[i] = 0;
        }
      }
      else if (tamLinha[i] < TAM_LINHA - 1) {   // <-- 2) um "(" a menos
        buffer_linha[i][tamLinha[i]] = c;    // guarda o byte na posição atual
        tamLinha[i]++;                       // avança a posição
      }
      // se não couber: ignora o byte (a linha longa demais é cortada)
    }

    // (b) se o cliente desconectou, libera o slot
    if (!clients[i].connected()) {           // <-- 3) clients, () e o "!"
      clients[i].stop();                     // <-- 4) libera a conexão no ESP
      clienteAtivo[i] = false;               //        libera o slot
      LOG("[TCP] slot %d liberado\n", i);
    }
  }

  // ---------- Sinal de vida (diagnóstico) ----------
  /*static uint32_t tVida = 0;
  if (millis() - tVida >= 3000) {
    tVida = millis();
    LOG("[DA] vivo | wifi %d | slots %d%d%d%d | saidas %d%d%d\n",
        wifiConectadoAgora,
        clienteAtivo[0], clienteAtivo[1], clienteAtivo[2], clienteAtivo[3],
        saida[0].connected(), saida[1].connected(), saida[2].connected());
  }*/
  
  // ---------- Linhas vindas do STM32 (UART) ----------
  while (Serial.available()) {
   char c = Serial.read();
  //LOG("[UART] byte %d\n", c);
    if (c == '\n' || c == '\r') {
     if (tamUart > 0) {
        if (linhaUart[0] == 'B' && linhaUart[1] == ':') {
          linhaUart[tamUart] = '\0';                  // termina o texto para o %s
          LOG("[UART] enviar: %s\n", linhaUart + 2);  // +2 pula o "B:"

          // envia a todos os receptores conectados, num único write cada
          linhaUart[tamUart] = '\n';                  // agora a linha termina em \n
          for (int k = 0; k < N_RECEPTORES; k++) {
            /*if (saida[k].connected()) {
              saida[k].write((const uint8_t*)(linhaUart + 2), tamUart - 1);
            }*/
            if (saida[k].connected()) {
              size_t n = saida[k].write((const uint8_t*)(linhaUart + 2), tamUart - 1);
              LOG("[SAIDA] %s: %u de %u bytes\n", receptores[k].nome, n, tamUart - 1);
            } else {
              LOG("[SAIDA] %s: desconectado, nao enviado\n", receptores[k].nome);
            }
          }
        }
        tamUart = 0;                                  // descarta a linha em qualquer caso
      }
    }
    else if (tamUart < TAM_LINHA - 1) {
      linhaUart[tamUart] = c;                         // guarda o byte na posição atual
      tamUart++;                                      // avança a posição
    }
  }

  // ---------- Conexões de saída (receptores) ----------
  if (wifiConectadoAgora) {
    for (int k = 0; k < N_RECEPTORES; k++) {

       // 1) detecta a queda (borda de descida)
      bool conectadoAgora = saida[k].connected();       // estado atual deste receptor
      if (saidaAntes[k] && !conectadoAgora) {           // estava conectado e agora não está
        LOG("[SAIDA] desconectado do %s\n", receptores[k].nome);
      }
      saidaAntes[k] = conectadoAgora;

      if (!saida[k].connected() && millis() - tTentativa[k] >= 500) {
        tTentativa[k] = millis();
        saida[k].setTimeout(100);                  // espera no máximo 100 ms
        if (saida[k].connect(receptores[k].ip, receptores[k].porta)) {
          saida[k].setNoDelay(true);               // desliga o Nagle nessa conexão
          LOG("[SAIDA] conectado ao %s\n", receptores[k].nome);
        }
      }
    }
  }































}


