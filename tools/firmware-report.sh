#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'EOF'
Usage:
  firmware-report.sh --elf <path> --bin <path> [--variant <name>] [--output <path>] [--flash-limit <bytes>] [--ram-limit <bytes>]

Reports embedded firmware size statistics:
  - flash used = text + data
  - RAM used   = data + bss
  - raw .bin payload size
EOF
}

ELF_PATH=""
BIN_PATH=""
VARIANT_NAME=""
OUTPUT_PATH=""
FLASH_LIMIT=""
RAM_LIMIT=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --elf)
      ELF_PATH="$2"
      shift 2
      ;;
    --bin)
      BIN_PATH="$2"
      shift 2
      ;;
    --variant)
      VARIANT_NAME="$2"
      shift 2
      ;;
    --output)
      OUTPUT_PATH="$2"
      shift 2
      ;;
    --flash-limit)
      FLASH_LIMIT="$2"
      shift 2
      ;;
    --ram-limit)
      RAM_LIMIT="$2"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Unknown argument: $1" >&2
      usage >&2
      exit 1
      ;;
  esac
done

if [[ -z "$ELF_PATH" || -z "$BIN_PATH" ]]; then
  usage >&2
  exit 1
fi

if [[ ! -f "$ELF_PATH" ]]; then
  echo "ELF file not found: $ELF_PATH" >&2
  exit 1
fi

if [[ ! -f "$BIN_PATH" ]]; then
  echo "BIN file not found: $BIN_PATH" >&2
  exit 1
fi

if ! command -v arm-none-eabi-size >/dev/null 2>&1; then
  echo "arm-none-eabi-size not found in PATH" >&2
  exit 1
fi

SIZE_LINE="$(arm-none-eabi-size --format=berkeley "$ELF_PATH" | awk 'NR==2 {print $1" "$2" "$3}')"
TEXT_SIZE="$(awk '{print $1}' <<<"$SIZE_LINE")"
DATA_SIZE="$(awk '{print $2}' <<<"$SIZE_LINE")"
BSS_SIZE="$(awk '{print $3}' <<<"$SIZE_LINE")"
BIN_SIZE="$(stat -c %s "$BIN_PATH")"

FLASH_USED=$((TEXT_SIZE + DATA_SIZE))
RAM_USED=$((DATA_SIZE + BSS_SIZE))

format_percent() {
  local used="$1"
  local limit="$2"
  awk -v used="$used" -v limit="$limit" 'BEGIN { printf "%.1f", (used / limit) * 100.0 }'
}

FLASH_PERCENT="n/a"
if [[ -n "$FLASH_LIMIT" && "$FLASH_LIMIT" -gt 0 ]]; then
  FLASH_PERCENT="$(format_percent "$FLASH_USED" "$FLASH_LIMIT")%"
fi

RAM_PERCENT="n/a"
if [[ -n "$RAM_LIMIT" && "$RAM_LIMIT" -gt 0 ]]; then
  RAM_PERCENT="$(format_percent "$RAM_USED" "$RAM_LIMIT")%"
fi

REPORT="$(
  cat <<EOF
======================================================================
FIRMWARE SIZE REPORT
======================================================================
Variant:                             ${VARIANT_NAME:-unknown}
ELF file:                            $ELF_PATH
BIN file:                            $BIN_PATH
----------------------------------------------------------------------
Flash used (text + data):            $FLASH_USED bytes
Flash limit:                         ${FLASH_LIMIT:-unknown} bytes
Flash usage:                         $FLASH_PERCENT

RAM used (data + bss):               $RAM_USED bytes
RAM limit:                           ${RAM_LIMIT:-unknown} bytes
RAM usage:                           $RAM_PERCENT

BIN payload size:                    $BIN_SIZE bytes
======================================================================
DONE
EOF
)"

printf '%s\n' "$REPORT"

if [[ -n "$OUTPUT_PATH" ]]; then
  mkdir -p "$(dirname "$OUTPUT_PATH")"
  printf '%s\n' "$REPORT" >"$OUTPUT_PATH"
fi
