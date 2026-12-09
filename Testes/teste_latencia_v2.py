"""
teste_latencia_v2.py — Requisito de 10 ms do DA (ponte ESP8266 v2 + STM32)

O que este script faz (ele faz o papel do Módulo 2):
  1. Escuta as portas 5200, 5300 e 5400. O ESP se conecta nelas sozinho, e o
     IP de quem conecta na 5200 é o IP do ESP (não precisa digitar).
     Escutar as três evita que o ESP fique tentando reconectar (connect()
     bloqueante) durante a medição.
  2. Conecta na porta 5600 do ESP e manda N comandos 102/10, alternando
     ABRIR e FECHAR, um de cada vez.
  3. Para cada comando, espera o 102/11 com o mesmo idComando chegar na 5200 e
     mede o tempo de ida e volta (RTT) pelo relógio do PC.
  4. Lê o campo "latInternaUs" do 102/11: o tempo que o próprio STM32 mediu
     entre receber a linha pela UART e energizar a bobina.
  5. Manda um heartbeat 1/1 a cada 1 s, para o DA ficar no E4 (e não no E8).
  6. Com NTP na ponte: o "ts" de cada comando é o relógio deste PC (epoch ms) e
     o DA devolve "tsExecucao" (instante da bobina, no relógio NTP dele).
     tsExecucao - ts = atraso de UM sentido estimado (PC -> Wi-Fi -> DA -> bobina).
     É só uma estimativa: inclui o erro entre o relógio do Windows e o NTP.

Como ler o resultado:
  - Requisito (do comando chegar ao DA até o contato do relé mudar):
        transferência UART ESP->STM32 (calculada) + latInternaUs (medida)
        + tempo mecânico do relé (datasheet do HFD2)
    O trecho de Wi-Fi até o DA é da rede, não do DA.
  - RTT: PC -> Wi-Fi -> ESP -> UART -> STM32 -> relé -> UART -> ESP -> Wi-Fi -> PC.
    É um limite superior bem folgado (inclui a rede duas vezes).

Uso (no cmd, dentro da pasta Testes; o servidor_teste.py NÃO pode estar rodando):
    python teste_latencia_v2.py
    python teste_latencia_v2.py -n 300 --intervalo 0.2
  (padrão: 1000 comandos a cada 0,25 s -> ~5 min; o relé comuta 1000 vezes)
IP_M2/IP_M3/IP_M4 no config.h do ESP = IP deste PC.
Firewall: o Python precisa estar liberado na rede (privada) para o ESP conectar.
Gera um CSV com todas as medidas. Só usa a biblioteca padrão.
"""
import argparse
import csv
import json
import socket
import statistics
import threading
import time
from datetime import datetime

PORTAS = {5200: "M2", 5300: "M3", 5400: "M4"}
ID_CHAVE = 3                    # app_config.h -> ID_CHAVE
BAUD_UART = 2_000_000           # UART ESP <-> STM32
MECANICO_RELE_US = 4500         # HFD2: tempo de operação máximo (datasheet)
REQUISITO_US = 10_000
EPOCH_2020_MS = 1_577_836_800_000  # ts maior que isto = horário NTP

respostas = {}                  # idComando -> (instante de chegada, json)
cond = threading.Condition()
ip_esp = None
esp_conectou = threading.Event()


def escutar(porta):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", porta))
    srv.listen(4)
    while True:
        conn, end = srv.accept()
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        threading.Thread(target=ler, args=(conn, end, porta), daemon=True).start()


def ler(conn, end, porta):
    """Lê as linhas de uma conexão do ESP; guarda os 102/11 que chegam na 5200."""
    global ip_esp
    if porta == 5200:
        ip_esp = end[0]
        esp_conectou.set()
    buf = b""
    try:
        while True:
            dados = conn.recv(4096)
            if not dados:
                break
            t = time.perf_counter()          # instante de chegada (antes de separar as linhas)
            buf += dados
            while b"\n" in buf:
                linha, buf = buf.split(b"\n", 1)
                if porta != 5200:
                    continue
                try:
                    j = json.loads(linha)
                except ValueError:
                    print("  [aviso] linha invalida na 5200:", linha[:80])
                    continue
                if j.get("tipo") == "102/11":
                    with cond:
                        respostas[j.get("idComando")] = (t, j)
                        cond.notify_all()
    except OSError:
        pass
    finally:
        conn.close()


def pacote(dados):
    return (json.dumps(dados, separators=(",", ":")) + "\n").encode()


def resumo(nome, valores, unidade):
    if not valores:
        print(f"  {nome}: sem dados")
        return
    v = sorted(valores)
    p = lambda q: v[min(len(v) - 1, int(q * len(v)))]
    print(f"  {nome} ({unidade}): min {v[0]:.0f} | mediana {statistics.median(v):.0f} | "
          f"media {statistics.mean(v):.0f} | p95 {p(0.95):.0f} | p99 {p(0.99):.0f} | max {v[-1]:.0f}")


def main():
    ap = argparse.ArgumentParser(description="Mede o requisito de 10 ms do DA")
    ap.add_argument("-n", type=int, default=1000, help="numero de comandos (padrao 1000)")
    ap.add_argument("--intervalo", type=float, default=0.25, help="segundos entre comandos (padrao 0.25)")
    ap.add_argument("--ip", help="IP do ESP (se omitido, descobre pela conexao na 5200)")
    args = ap.parse_args()

    for p in PORTAS:
        threading.Thread(target=escutar, args=(p,), daemon=True).start()

    ip = args.ip
    if not ip:
        print("Esperando o ESP conectar na porta 5200 (ate 30 s)...")
        if not esp_conectou.wait(30):
            print("O ESP nao conectou. Confira IP_M2/IP_M3/IP_M4 no config.h do ESP (= IP deste PC) e o firewall.")
            return
        ip = ip_esp
    print(f"ESP em {ip}. Aguardando 2 s para M3 e M4 conectarem tambem...")
    time.sleep(2)

    s = socket.create_connection((ip, 5600), timeout=5)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    seq = 0
    def heartbeat():
        nonlocal seq
        seq += 1
        s.sendall(pacote({"tipo": "1/1", "versao": 1, "modulo": "2", "idOrigem": 2,
                          "seq": seq, "ts": int(time.time() * 1000), "intervaloMs": 1000}))
    heartbeat()
    t_hb = time.monotonic()

    base = int(time.time())
    linhas_csv, rtts, internos, uarts, atrasos = [], [], [], [], []
    contagem = {}
    perdidos = 0
    print(f"Enviando {args.n} comandos (ABRIR/FECHAR alternados) a cada {args.intervalo} s...\n")

    for i in range(args.n):
        acao = "ABRIR" if i % 2 == 0 else "FECHAR"
        id_cmd = f"lat-{base}-{i}"
        seq += 1
        ts_envio = int(time.time() * 1000)          # relógio deste PC, epoch ms
        dados = pacote({"tipo": "102/10", "versao": 1, "modulo": "2", "idOrigem": 2,
                        "seq": seq, "ts": ts_envio, "idComando": id_cmd, "idChave": ID_CHAVE,
                        "acao": acao, "origemComando": "PROTECAO"})
        # o ESP manda "R:" + linha ao STM32: 10 bits por byte (8N1)
        uart_us = (len(dados) + 2) * 10 / BAUD_UART * 1e6

        t0 = time.perf_counter()
        s.sendall(dados)
        with cond:
            chegou = cond.wait_for(lambda: id_cmd in respostas, timeout=1.0)
        if chegou:
            t1, j = respostas.pop(id_cmd)
            rtt_us = (t1 - t0) * 1e6
            interno = j.get("latInternaUs")
            rtts.append(rtt_us)
            uarts.append(uart_us)
            if interno:
                internos.append(interno)
            ts_exec = j.get("tsExecucao")
            atraso = ""
            if isinstance(ts_exec, int) and ts_exec > EPOCH_2020_MS:
                atraso = ts_exec - ts_envio
                atrasos.append(atraso)
            res = j.get("resultado")
            contagem[res] = contagem.get(res, 0) + 1
            linhas_csv.append([i, acao, res, j.get("estado"), f"{rtt_us:.0f}", interno,
                               f"{uart_us:.0f}", ts_envio, ts_exec, atraso])
            if i % 50 == 0:
                print(f"  #{i:4d} {acao:6s} {res:12s} RTT {rtt_us/1000:6.2f} ms"
                      f" | interno {interno} us | tsExec-ts {atraso} ms")
        else:
            perdidos += 1
            contagem["SEM_RESPOSTA"] = contagem.get("SEM_RESPOSTA", 0) + 1
            linhas_csv.append([i, acao, "SEM_RESPOSTA", "", "", "", f"{uart_us:.0f}",
                               ts_envio, "", ""])
            print(f"  #{i:4d} {acao:6s} sem resposta em 1 s")

        if time.monotonic() - t_hb >= 1.0:
            heartbeat()
            t_hb = time.monotonic()
        time.sleep(args.intervalo)

    s.close()

    nome = f"latencia_v2_{datetime.now():%Y%m%d_%H%M%S}.csv"
    with open(nome, "w", newline="") as f:
        w = csv.writer(f, delimiter=";")
        w.writerow(["n", "acao", "resultado", "estado", "rtt_us", "latInterna_us", "uart_calc_us",
                    "ts_envio_pc_ms", "tsExecucao_ms", "tsExec_menos_ts_ms"])
        w.writerows(linhas_csv)

    print(f"\n===== RESULTADO ({args.n} comandos, {perdidos} sem resposta) =====")
    resumo("Interno STM32 (linha recebida -> bobina)", internos, "us")
    resumo("Transferencia UART ESP->STM32 (calculada)", uarts, "us")
    resumo("RTT PC->DA->PC (inclui Wi-Fi 2x)", rtts, "us")
    if atrasos:
        resumo("tsExecucao - ts (NTP, 1 sentido, estimado)", atrasos, "ms")
        print("    (inclui o erro entre o relogio do Windows e o NTP; valores negativos = PC adiantado)")
    else:
        print("  tsExecucao - ts: sem horario NTP no DA (ts ainda e 'ms desde o boot')")
    print("  Resultados:", ", ".join(f"{k} {v}" for k, v in sorted(contagem.items())))

    if internos:
        pior = max(internos) + max(uarts) + MECANICO_RELE_US
        print("\n  Requisito de 10 ms (do comando chegar ao DA ao contato do rele mudar), pior caso:")
        print(f"    UART {max(uarts):.0f} us + STM32 {max(internos)} us + mecanico {MECANICO_RELE_US} us"
              f" = {pior/1000:.2f} ms  ->  {'ATENDE' if pior <= REQUISITO_US else 'NAO ATENDE'}")
        print("    (o tempo que o ESP leva para tirar o pacote do TCP e por na UART nao entra:"
              " e de microssegundos com M2, M3 e M4 conectados)")
    print(f"\n  Medidas salvas em {nome}")


if __name__ == "__main__":
    main()
