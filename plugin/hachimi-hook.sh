#!/usr/bin/env bash
# Zero-dependency pure-Bash Antigravity hook forwarder for WSL2 / SSH Linux.
HOST="${HACHIMI_HOST:-127.0.0.1}"
PORT="${HACHIMI_PORT:-47832}"
SRC="${HACHIMI_SRC:-${WSL_DISTRO_NAME:+wsl:$WSL_DISTRO_NAME}}"
[ -n "$SRC" ] || SRC="ssh:$(hostname -s 2>/dev/null || hostname 2>/dev/null || echo linux)"

RAW=""
if [ ! -t 0 ]; then
  RAW="$(head -c 65536 2>/dev/null || true)"
fi

if [ -n "$RAW" ]; then
  EV="" CID="" RSN=""
  if command -v jq >/dev/null 2>&1; then
    EV="$(printf '%s' "$RAW" | jq -r '.hookEventName // .event // empty' 2>/dev/null || true)"
    CID="$(printf '%s' "$RAW" | jq -r '.conversationId // .cid // empty' 2>/dev/null || true)"
    RSN="$(printf '%s' "$RAW" | jq -r '.terminationReason // .reason // empty' 2>/dev/null || true)"
  else
    EV="$(printf '%s' "$RAW" | sed -n 's/.*"hookEventName"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
    [ -n "$EV" ] || EV="$(printf '%s' "$RAW" | sed -n 's/.*"event"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
    CID="$(printf '%s' "$RAW" | sed -n 's/.*"conversationId"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
    [ -n "$CID" ] || CID="$(printf '%s' "$RAW" | sed -n 's/.*"cid"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
    RSN="$(printf '%s' "$RAW" | sed -n 's/.*"terminationReason"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
    [ -n "$RSN" ] || RSN="$(printf '%s' "$RAW" | sed -n 's/.*"reason"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n1)"
  fi

  # Strip quotes, backslashes, and control characters for safe single-line JSON
  clean() { printf '%s' "$1" | tr -d '"\\\r\n\t'; }
  EV="$(clean "$EV")"
  CID="$(clean "$CID")"
  RSN="$(clean "$RSN")"
  SRC_CLEAN="$(clean "$SRC")"

  if [ -n "$EV" ]; then
    PAYLOAD="{\"event\":\"$EV\",\"cid\":\"$CID\",\"reason\":\"$RSN\",\"src\":\"$SRC_CLEAN\"}"
    timeout 0.15 bash -c 'exec 3<>/dev/tcp/"$1"/"$2" && printf "%s\n" "$3" >&3 && exec 3>&-' _ "$HOST" "$PORT" "$PAYLOAD" >/dev/null 2>&1 || true
  fi
fi

printf '{}\n'
exit 0
