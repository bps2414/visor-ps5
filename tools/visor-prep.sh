#!/usr/bin/env bash
# Prepara o Meta Quest via USB para o Visor (PS5) encontrar automaticamente.
# Uso:
#   bash tools/visor-prep.sh [--port 5555] [--ps5 192.168.1.50] [--open] [--no-ps5]
set -euo pipefail

PORT=5555
PS5_IP=""
NO_PS5=0
OPEN_APP=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    --port|-p) PORT="$2"; shift 2 ;;
    --ps5)     PS5_IP="$2"; shift 2 ;;
    --no-ps5)  NO_PS5=1; shift ;;
    --open)    OPEN_APP=1; shift ;;
    *) echo "Opcao desconhecida: $1"; exit 1 ;;
  esac
done

if ! command -v adb >/dev/null 2>&1; then
  echo "[ERRO] 'adb' nao encontrado no PATH. Instale android-tools-adb / platform-tools."
  exit 1
fi

echo "=============================================="
echo "  Visor Prep - Preparar Meta Quest para PS5"
echo "=============================================="

adb start-server >/dev/null

echo ""
echo "==> 1/4 Aguardando Meta Quest no cabo USB..."
SERIAL=""
WARNED_UNAUTH=0
WARNED_NONE=0
while [[ -z "$SERIAL" ]]; do
  UNAUTH=0
  while IFS=$'\t' read -r dev state; do
    [[ -z "${dev:-}" || "$dev" == "List of devices"* ]] && continue
    [[ "$dev" == *:* ]] && continue # ignora conexoes TCP
    if [[ "$state" == "device" ]]; then
      SERIAL="$dev"
      break
    elif [[ "$state" == "unauthorized" ]]; then
      UNAUTH=1
    fi
  done < <(adb devices | tr -d '\r')

  [[ -n "$SERIAL" ]] && break
  if [[ "$UNAUTH" -eq 1 && "$WARNED_UNAUTH" -eq 0 ]]; then
    echo "  [!] Quest detectado sem autorizacao. Coloque o oculos e aceite 'Sempre permitir'."
    WARNED_UNAUTH=1
  elif [[ "$UNAUTH" -eq 0 && "$WARNED_NONE" -eq 0 ]]; then
    echo "  Conecte o Quest com o cabo USB (Ctrl+C para sair)..."
    WARNED_NONE=1
  fi
  sleep 1
done
echo "  [OK] Headset conectado: $SERIAL"

echo ""
echo "==> 2/4 Lendo dados e IP Wi-Fi..."
MODEL="$(adb -s "$SERIAL" shell getprop ro.product.model | tr -d '\r\n')"
[[ -z "$MODEL" ]] && MODEL="Quest"
REAL_SERIAL="$(adb -s "$SERIAL" shell getprop ro.serialno | tr -d '\r\n')"
[[ -z "$REAL_SERIAL" ]] && REAL_SERIAL="$SERIAL"

QUEST_IP="$(adb -s "$SERIAL" shell ip -4 addr show wlan0 2>/dev/null | sed -n 's/.*inet \([0-9.]*\)\/.*/\1/p' | head -n1)"
if [[ -z "$QUEST_IP" ]]; then
  QUEST_IP="$(adb -s "$SERIAL" shell ip route 2>/dev/null | sed -n 's/.*src \([0-9.]*\).*/\1/p' | head -n1)"
fi
if [[ -z "$QUEST_IP" ]]; then
  echo "  [ERRO] Nao consegui ler o IP Wi-Fi do Quest. Conecte-o no Wi-Fi primeiro."
  exit 1
fi
echo "  [OK] Modelo : $MODEL"
echo "  [OK] Serial : $REAL_SERIAL"
echo "  [OK] IP WiFi: $QUEST_IP"

echo ""
echo "==> 3/4 Ativando ADB por Wi-Fi na porta $PORT..."
adb -s "$SERIAL" tcpip "$PORT"

OK=0
for _ in 1 2 3 4; do
  sleep 1
  if (exec 3<>"/dev/tcp/$QUEST_IP/$PORT") 2>/dev/null; then
    exec 3>&- 3<&-
    OK=1
    break
  fi
done
if [[ "$OK" -eq 1 ]]; then
  echo "  [OK] Confirmado! $QUEST_IP:$PORT esta acessivel na rede."
else
  echo "  [!] Nao consegui confirmar acesso TCP em $QUEST_IP:$PORT a partir deste PC."
fi

urlencode() {
  python3 -c 'import urllib.parse,sys; print(urllib.parse.quote(sys.argv[1]))' "$1" 2>/dev/null \
    || printf '%s' "$1" | sed 's/ /%20/g'
}

if [[ "$NO_PS5" -eq 0 && -n "$PS5_IP" ]] && command -v curl >/dev/null 2>&1; then
  echo ""
  echo "==> 4/4 Cadastrando headset no Visor do PS5 ($PS5_IP)..."
  if curl -fsS --max-time 2 "http://${PS5_IP}:8744/status" | grep -q "visor-ok"; then
    QNAME="$(urlencode "$MODEL")"
    QSER="$(urlencode "$REAL_SERIAL")"
    curl -fsS --max-time 3 "http://${PS5_IP}:8744/register?host=${QUEST_IP}&port=${PORT}&name=${QNAME}&serial=${QSER}&tls=0" >/dev/null
    echo "  [OK] Headset cadastrado no Visor do PS5!"
    if [[ "$OPEN_APP" -eq 1 ]]; then
      curl -fsS --max-time 3 "http://${PS5_IP}:8744/" >/dev/null || true
      echo "  [OK] Visor aberto na TV!"
    fi
  else
    echo "  [!] PS5 em $PS5_IP nao respondeu na porta 8744."
  fi
fi

echo ""
echo "=============================================="
echo "  Pronto! Pode desconectar o cabo USB."
echo "  Headset : $MODEL"
echo "  Endereco: ${QUEST_IP}:${PORT}"
echo "=============================================="
