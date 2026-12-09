"""
teste_conexao.py — Diagnóstico rápido da conexão com o DA (Módulo 6)

Faz o papel dos Módulos 2, 3 e 4 por alguns segundos e confere, passo a passo,
se o caminho todo funciona:

  1. Escuta as portas 5200 (M2), 5300 (M3) e 5400 (M4) e espera o ESP
     conectar nelas. O IP de quem conecta é o IP do ESP.
  2. Conecta na porta 5600 do ESP (o servidor do DA).
  3. Manda heartbeats 1/1 como se fosse o M2 (o DA fica no E4, não no E8).
  4. Fica ouvindo e conta o que o DA manda: 102/1 (estado da chave) e 1/1.
  5. Manda UM comando 102/10 para OUTRA chave (idChave 999). O DA responde
     102/11 REJEITADO e o relé NÃO mexe. Assim o caminho de comando é testado
     sem acionar a chave. Mede o tempo de ida e volta.
  6. Confere o horário: se o "ts" dos pacotes é epoch em ms (NTP funcionando)
     e quanto ele difere do relógio deste PC.

No fim, mostra uma lista de verificações com OK / FALHOU e uma dica para cada falha.

Antes de rodar:
  - No config.h do ESP, IP_M2, IP_M3 e IP_M4 = IP deste PC (ipconfig).
  - Nenhum outro programa usando as portas 5200/5300/5400 neste PC
    (feche o servidor_teste.py e o teste_latencia_v2.py).
  - Firewall: rede marcada como PRIVADA, Python liberado.

Uso (no cmd, dentro da pasta Testes):
    python teste_conexao.py
    python teste_conexao.py --ip 172.20.10.5      (se o ESP não conectar nas portas)
    python teste_conexao.py --tempo 10            (observa por 10 s)
Só usa a biblioteca padrão do Python 3.
"""
import argparse
import json
import socket
import threading
import time
from datetime import datetime

PORTAS = {5200: "M2", 5300: "M3", 5400: "M4"}
ID_CHAVE_ERRADA = 999              # não é a chave deste DA -> REJEITADO, relé parado
EPOCH_2020_MS = 1_577_836_800_000  # ts maior que isto = horário real (NTP)

trava = threading.Lock()
conectados = {}        # nome do módulo -> IP de quem conectou (o ESP)
recebidos = []         # (porta, instante epoch do PC em ms, json)
esp_conectou = threading.Event()
resposta = threading.Event()
resp_info = {}


def agora_ms():
    return time.time() * 1000.0


def log(msg):
    with trava:
        print(f"{datetime.now():%H:%M:%S.%f}"[:-3] + "  " + msg, flush=True)


def escutar(porta, nome, falhas):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        srv.bind(("0.0.0.0", porta))
    except OSError:
        falhas.append(porta)
        return
    srv.listen(4)
    while True:
        conn, end = srv.accept()
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        threading.Thread(target=ler, args=(conn, end, porta, nome), daemon=True).start()


def ler(conn, end, porta, nome):
    with trava:
        conectados[nome] = end[0]
    log(f"[{nome}] o ESP conectou ({end[0]})")
    esp_conectou.set()
    buf = b""
    try:
        while True:
            dados = conn.recv(4096)
            if not dados:
                break
            t = agora_ms()
            buf += dados
            while b"\n" in buf:
                linha, buf = buf.split(b"\n", 1)
                linha = linha.strip()
                if not linha:
                    continue
                try:
                    j = json.loads(linha)
                except ValueError:
                    log(f"[{nome}] linha que nao e JSON: {linha[:80]!r}")
                    continue
                with trava:
                    recebidos.append((porta, t, j))
                if j.get("tipo") == "102/11" and j.get("idComando") == resp_info.get("id"):
                    resp_info["t"] = time.perf_counter()
                    resp_info["json"] = j
                    resposta.set()
    except OSError:
        pass
    finally:
        conn.close()
        log(f"[{nome}] conexao fechada")


def pacote(d):
    return (json.dumps(d, separators=(",", ":")) + "\n").encode()


def main():
    ap = argparse.ArgumentParser(description="Diagnostico da conexao com o DA (Modulo 6)")
    ap.add_argument("--ip", help="IP do ESP (se omitido, descobre quando ele conectar)")
    ap.add_argument("--tempo", type=float, default=5.0, help="segundos ouvindo o DA (padrao 5)")
    args = ap.parse_args()

    verificacoes = []      # (descricao, ok, dica)

    def checa(desc, ok, dica=""):
        verificacoes.append((desc, ok, dica))

    # ---------- 1. Portas dos receptores ----------
    falhas_bind = []
    for porta, nome in PORTAS.items():
        threading.Thread(target=escutar, args=(porta, nome, falhas_bind), daemon=True).start()
    time.sleep(0.3)
    checa("Portas 5200/5300/5400 livres neste PC", not falhas_bind,
          f"porta(s) {falhas_bind} em uso: feche o servidor_teste.py / outro teste")

    ip = args.ip
    print(f"\nEsperando o ESP conectar nas portas 5200/5300/5400 (ate 30 s)...")
    esp_conectou.wait(30)
    time.sleep(2)                      # da tempo dos outros dois conectarem
    with trava:
        cons = dict(conectados)
    for nome in PORTAS.values():
        checa(f"ESP conectou na porta do {nome}", nome in cons,
              f"confira IP_{nome} no config.h do ESP (= IP deste PC) e o firewall")
    if not ip:
        ip = next(iter(cons.values()), None)
    if not ip:
        mostrar(verificacoes)
        print("\nSem o IP do ESP nao da para continuar. Rode de novo com --ip <IP do ESP>.")
        print("(O IP aparece no Monitor Serial com DEBUG_LOG 1, ou na lista do hotspot.)")
        return
    print(f"ESP em {ip}")

    # ---------- 2. Servidor 5600 do DA ----------
    try:
        t0 = time.perf_counter()
        s = socket.create_connection((ip, 5600), timeout=5)
        t_con = (time.perf_counter() - t0) * 1000
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        checa(f"Conexao na porta 5600 do ESP ({t_con:.0f} ms)", True)
    except OSError as e:
        checa("Conexao na porta 5600 do ESP", False,
              f"{e}. ESP ligado e na mesma rede? IP certo? (ping {ip})")
        mostrar(verificacoes)
        return

    # ---------- 3 e 4. Heartbeats e escuta ----------
    seq = 0

    def envia(d):
        nonlocal seq
        seq += 1
        d.update({"versao": 1, "modulo": "2", "idOrigem": 2, "seq": seq, "ts": int(agora_ms())})
        s.sendall(pacote(d))

    print(f"Ouvindo o DA por {args.tempo:.0f} s (mandando heartbeat 1/1 a cada 1 s)...")
    fim = time.monotonic() + args.tempo
    while time.monotonic() < fim:
        envia({"tipo": "1/1", "intervaloMs": 1000})
        time.sleep(min(1.0, max(0.0, fim - time.monotonic())))

    # ---------- 5. Comando para outra chave (REJEITADO, rele parado) ----------
    resp_info["id"] = f"conexao-{int(time.time())}"
    t0 = time.perf_counter()
    envia({"tipo": "102/10", "idComando": resp_info["id"], "idChave": ID_CHAVE_ERRADA,
           "acao": "ABRIR", "origemComando": "PROTECAO"})
    chegou = resposta.wait(2.0)
    if chegou:
        j = resp_info["json"]
        rtt = (resp_info["t"] - t0) * 1000
        checa(f"Comando -> 102/11 {j.get('resultado')} em {rtt:.1f} ms (rele nao mexe)",
              j.get("resultado") == "REJEITADO",
              "esperado REJEITADO para idChave 999")
    else:
        checa("Comando -> resposta 102/11 na porta 5200", False,
              "o 5600 recebeu, mas nao voltou nada: STM32 ligado? fios TX/RX? DEBUG_LOG 0?")
    s.close()

    # ---------- 6. O que chegou + horario ----------
    with trava:
        rec = list(recebidos)
    tipos = {}
    for porta, t, j in rec:
        chave = (PORTAS[porta], j.get("tipo"))
        tipos[chave] = tipos.get(chave, 0) + 1
    print("\nPacotes recebidos do DA:")
    for (nome, tipo), n in sorted(tipos.items()):
        print(f"  {nome:3s} {tipo:7s} x{n}")

    estados = [j for _, _, j in rec if j.get("tipo") == "102/1"]
    checa("102/1 (estado da chave) chegando",
          bool(estados), "o DA so manda com a rede pronta (S:WIFI=1); confira a UART")
    if estados:
        u = estados[-1]
        print(f"  Ultimo 102/1: estado {u.get('estado')}, modo {u.get('modo')}")
    checa("Heartbeat 1/1 do DA chegando",
          any(j.get("tipo") == "1/1" for _, _, j in rec), "")

    difs = [j["ts"] - t for _, t, j in rec if isinstance(j.get("ts"), int) and j["ts"] > 0]
    if difs:
        com_ntp = all(j["ts"] > EPOCH_2020_MS for _, _, j in rec if isinstance(j.get("ts"), int))
        if com_ntp:
            difs.sort()
            med = difs[len(difs) // 2]
            checa(f"Horario NTP no ts (DA - este PC: mediana {med:+.0f} ms, "
                  f"de {difs[0]:+.0f} a {difs[-1]:+.0f} ms)", True)
            print("\n  Obs.: a diferenca inclui o atraso do Wi-Fi e o erro do relogio do Windows.")
            print("  Se passar de ~1 s, sincronize o relogio do PC (Configuracoes > Hora >"
                  " Sincronizar agora).")
        else:
            checa("Horario NTP no ts", False,
                  "ts ainda e 'ms desde o boot': hotspot com internet? veja [NTP] no Monitor"
                  " Serial (DEBUG_LOG 1)")
    mostrar(verificacoes)


def mostrar(verificacoes):
    print("\n========== VERIFICACOES ==========")
    for desc, ok, dica in verificacoes:
        print(f"  [{'OK' if ok else 'FALHOU':6s}] {desc}")
        if not ok and dica:
            print(f"           -> {dica}")
    n_ok = sum(1 for _, ok, _ in verificacoes if ok)
    print(f"  {n_ok}/{len(verificacoes)} OK")


if __name__ == "__main__":
    main()
