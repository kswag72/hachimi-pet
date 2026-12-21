#!/usr/bin/env bash
# Zero-dependency Antigravity hook forwarder for WSL2 / SSH Linux.
HOST="${HACHIMI_HOST:-127.0.0.1}"
PORT="${HACHIMI_PORT:-47832}"
SRC="${HACHIMI_SRC:-${WSL_DISTRO_NAME:+wsl:$WSL_DISTRO_NAME}}"
[ -n "$SRC" ] || SRC="ssh:$(hostname -s 2>/dev/null || hostname 2>/dev/null || echo linux)"

if command -v python3 >/dev/null 2>&1; then
  HACHIMI_HOST="$HOST" HACHIMI_PORT="$PORT" HACHIMI_SRC="$SRC" python3 -c '
import json, os, socket, sys
raw = sys.stdin.read(65536) if not sys.stdin.isatty() else ""
if not raw.strip(): raise SystemExit(0)
d = json.loads(raw)
ev = d.get("hookEventName") or d.get("event") or ""
if not ev: raise SystemExit(0)
msg = json.dumps({"event": ev, "cid": d.get("conversationId") or d.get("cid") or "", "reason": d.get("terminationReason") or d.get("reason") or "", "src": os.environ["HACHIMI_SRC"]}, separators=(",", ":")) + "\n"
with socket.create_connection((os.environ["HACHIMI_HOST"], int(os.environ["HACHIMI_PORT"])), timeout=0.15) as s:
    s.settimeout(0.15); s.sendall(msg.encode("utf-8"))
' 2>/dev/null || true
else
  RAW="$(head -c 65536 2>/dev/null || true)"
  EV="$(printf '%s' "$RAW" | sed -n 's/.*"hookEventName"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
  [ -n "$EV" ] || EV="$(printf '%s' "$RAW" | sed -n 's/.*"event"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
  CID="$(printf '%s' "$RAW" | sed -n 's/.*"conversationId"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
  RSN="$(printf '%s' "$RAW" | sed -n 's/.*"terminationReason"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
  if [ -n "$EV" ]; then
    PAYLOAD="{\"event\":\"$EV\",\"cid\":\"$CID\",\"reason\":\"$RSN\",\"src\":\"$SRC\"}"
    timeout 0.15 bash -c "exec 3<>/dev/tcp/$HOST/$PORT && printf '%s\n' \"\$1\" >&3 && exec 3>&-" _ "$PAYLOAD" >/dev/null 2>&1 || true
  fi
fi
printf '{}\n'
exit 0
