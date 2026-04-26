#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="${1:-.}"
cd "$ROOT_DIR"

if ! command -v cloc >/dev/null 2>&1; then
  echo "Error: cloc is not installed or not in PATH." >&2
  exit 1
fi

TEST_DIR_REGEX='(^|/)tests($|/)'

# Return "blank,comment,code" from cloc CSV output for a given base directory.
get_totals_triplet_at() {
  local base_dir="$1"
  shift
  local out
  out="$(cd "$base_dir" && cloc --csv --quiet "$@" 2>/dev/null || true)"
  awk -F, '$2=="SUM" {print $3 "," $4 "," $5}' <<<"$out"
}

# Return only "code" from cloc CSV output for a given base directory.
get_code_count_at() {
  local base_dir="$1"
  shift
  local out
  out="$(cd "$base_dir" && cloc --csv --quiet "$@" 2>/dev/null || true)"
  awk -F, '$2=="SUM" {print $5}' <<<"$out"
}

print_sep() {
  printf '%s\n' "======================================================================"
}

print_kv() {
  local key="$1"
  local value="$2"
  printf '%-36s %12s\n' "$key" "$value"
}

print_kv_delta() {
  local key="$1"
  local value="$2"
  local delta="$3"
  printf '%-36s %12s  %8s\n' "$key" "$value" "$delta"
}

format_delta() {
  local current="${1:-0}"
  local base="${2:-0}"
  local delta=$((current - base))
  if (( delta > 0 )); then
    printf '+%d' "$delta"
  elif (( delta < 0 )); then
    printf '%d' "$delta"
  else
    printf '0'
  fi
}

has_untracked_files() {
  [[ -n "$(git ls-files --others --exclude-standard 2>/dev/null || true)" ]]
}

has_tracked_changes() {
  ! git diff-index --quiet HEAD -- 2>/dev/null
}

is_git_dirty() {
  has_tracked_changes || has_untracked_files
}

git_ref_exists() {
  local ref="$1"
  git rev-parse --verify -q "$ref^{commit}" >/dev/null 2>&1
}

is_pr_event() {
  local event="${GITHUB_EVENT_NAME:-}"
  [[ "$event" == "pull_request" || "$event" == "pull_request_target" || "$event" == "pull_request_review" || "$event" == "pull_request_review_comment" ]]
}

get_push_before_sha() {
  local before_sha="${GITHUB_EVENT_BEFORE:-}"
  if [[ -n "$before_sha" ]]; then
    printf '%s' "$before_sha"
    return
  fi

  if [[ -n "${GITHUB_EVENT_PATH:-}" && -f "${GITHUB_EVENT_PATH}" ]]; then
    before_sha="$(python3 - "$GITHUB_EVENT_PATH" <<'PY'
import json
import sys

event_path = sys.argv[1]
before = ""
try:
    with open(event_path, "r", encoding="utf-8") as f:
        data = json.load(f)
    value = data.get("before", "")
    if isinstance(value, str):
        before = value
except Exception:
    pass
print(before, end="")
PY
)"
  fi

  printf '%s' "$before_sha"
}

create_snapshot_for_ref() {
  local ref="$1"
  local snapshot_dir="$2"
  mkdir -p "$snapshot_dir"
  git archive "$ref" | tar -x -C "$snapshot_dir"
}

set_local_compare_ref() {
  if is_git_dirty; then
    COMPARE_MODE="dirty-worktree"
    COMPARE_REF="HEAD"
  else
    COMPARE_MODE="clean-worktree"
    COMPARE_REF="HEAD~1"
  fi
}

HAS_SRC=0
HAS_APP=0
[[ -d src ]] && HAS_SRC=1
[[ -d app ]] && HAS_APP=1

if [[ "$HAS_SRC" -eq 0 && "$HAS_APP" -eq 0 ]]; then
  echo "Error: neither ./src nor ./app exists in: $PWD" >&2
  exit 1
fi

if ! git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
  echo "Error: this script requires a Git repository." >&2
  exit 1
fi

if ! git_ref_exists "HEAD"; then
  echo "Error: this script requires at least one commit (HEAD)." >&2
  exit 1
fi

NONTEST_TARGETS=()
TEST_TARGETS=()

if [[ "$HAS_SRC" -eq 1 ]]; then
  NONTEST_TARGETS+=(src)
  TEST_TARGETS+=(src)
fi

if [[ "$HAS_APP" -eq 1 ]]; then
  NONTEST_TARGETS+=(app)
fi

CURRENT_BASE_DIR="$PWD"

COMPARE_REF=""
COMPARE_MODE=""
COMPARE_NOTE=""

if [[ -n "${CLOC_COMPARE_REF:-}" ]]; then
  COMPARE_MODE="override-env"
  COMPARE_REF="$CLOC_COMPARE_REF"
elif [[ "${GITHUB_ACTIONS:-}" == "true" && "${GITHUB_EVENT_NAME:-}" == "push" ]]; then
  before_sha="$(get_push_before_sha)"
  if [[ -n "$before_sha" && "$before_sha" != "0000000000000000000000000000000000000000" ]]; then
    COMPARE_MODE="ci-push-before"
    COMPARE_REF="$before_sha"
  else
    COMPARE_NOTE="(push event without usable before SHA)"
  fi
elif [[ "${GITHUB_ACTIONS:-}" == "true" && is_pr_event && -n "${GITHUB_BASE_REF:-}" ]]; then
  base_branch_ref="origin/${GITHUB_BASE_REF}"
  if git_ref_exists "$base_branch_ref"; then
    merge_base="$(git merge-base HEAD "$base_branch_ref" || true)"
    if [[ -n "$merge_base" ]]; then
      COMPARE_MODE="ci-pr-merge-base"
      COMPARE_REF="$merge_base"
    else
      COMPARE_NOTE="(failed to compute merge-base with $base_branch_ref)"
    fi
  else
    COMPARE_NOTE="(missing base branch ref: $base_branch_ref)"
  fi
fi

if [[ -z "$COMPARE_REF" ]]; then
  set_local_compare_ref
fi

if ! git_ref_exists "$COMPARE_REF"; then
  previous_mode="$COMPARE_MODE"
  previous_ref="$COMPARE_REF"
  set_local_compare_ref
  if ! git_ref_exists "$COMPARE_REF"; then
    COMPARE_MODE="fallback-head"
    COMPARE_REF="HEAD"
  fi
  if [[ -n "$COMPARE_NOTE" ]]; then
    COMPARE_NOTE="$COMPARE_NOTE; "
  fi
  COMPARE_NOTE="${COMPARE_NOTE}(fallback from ${previous_mode}:${previous_ref} to ${COMPARE_MODE}:${COMPARE_REF})"
fi

SNAPSHOT_DIR="$(mktemp -d)"
TMP_SORT_FILE="$(mktemp)"
trap 'rm -rf "$SNAPSHOT_DIR"; rm -f "$TMP_SORT_FILE"' EXIT
create_snapshot_for_ref "$COMPARE_REF" "$SNAPSHOT_DIR"

NONTEST_TOTALS="$(get_totals_triplet_at "$CURRENT_BASE_DIR" "${NONTEST_TARGETS[@]}" --fullpath --not-match-d="$TEST_DIR_REGEX")"
NONTEST_BLANK="$(cut -d, -f1 <<<"${NONTEST_TOTALS:-0,0,0}")"
NONTEST_COMMENT="$(cut -d, -f2 <<<"${NONTEST_TOTALS:-0,0,0}")"
NONTEST_CODE="$(cut -d, -f3 <<<"${NONTEST_TOTALS:-0,0,0}")"

TEST_TOTALS="0,0,0"
if [[ "$HAS_SRC" -eq 1 ]]; then
  TEST_TOTALS="$(get_totals_triplet_at "$CURRENT_BASE_DIR" "${TEST_TARGETS[@]}" --fullpath --match-d="$TEST_DIR_REGEX")"
fi
TEST_BLANK="$(cut -d, -f1 <<<"${TEST_TOTALS:-0,0,0}")"
TEST_COMMENT="$(cut -d, -f2 <<<"${TEST_TOTALS:-0,0,0}")"
TEST_CODE="$(cut -d, -f3 <<<"${TEST_TOTALS:-0,0,0}")"

BASE_NONTEST_TOTALS="$(get_totals_triplet_at "$SNAPSHOT_DIR" "${NONTEST_TARGETS[@]}" --fullpath --not-match-d="$TEST_DIR_REGEX")"
BASE_NONTEST_BLANK="$(cut -d, -f1 <<<"${BASE_NONTEST_TOTALS:-0,0,0}")"
BASE_NONTEST_COMMENT="$(cut -d, -f2 <<<"${BASE_NONTEST_TOTALS:-0,0,0}")"
BASE_NONTEST_CODE="$(cut -d, -f3 <<<"${BASE_NONTEST_TOTALS:-0,0,0}")"

BASE_TEST_TOTALS="0,0,0"
if [[ "$HAS_SRC" -eq 1 ]]; then
  BASE_TEST_TOTALS="$(get_totals_triplet_at "$SNAPSHOT_DIR" "${TEST_TARGETS[@]}" --fullpath --match-d="$TEST_DIR_REGEX")"
fi
BASE_TEST_BLANK="$(cut -d, -f1 <<<"${BASE_TEST_TOTALS:-0,0,0}")"
BASE_TEST_COMMENT="$(cut -d, -f2 <<<"${BASE_TEST_TOTALS:-0,0,0}")"
BASE_TEST_CODE="$(cut -d, -f3 <<<"${BASE_TEST_TOTALS:-0,0,0}")"

declare -a MODULE_NAMES=()
declare -A CURRENT_MODULE_CODE_BY_NAME=()
declare -A BASE_MODULE_CODE_BY_NAME=()

if [[ "$HAS_SRC" -eq 1 ]]; then
  for d in src/*; do
    [[ -d "$d" ]] || continue
    name="$(basename "$d")"
    code="$(get_code_count_at "$CURRENT_BASE_DIR" "$d" --fullpath --not-match-d="$TEST_DIR_REGEX")"
    code="${code:-0}"
    CURRENT_MODULE_CODE_BY_NAME["$name"]="$code"
  done

  if [[ -d "$SNAPSHOT_DIR/src" ]]; then
    for d in "$SNAPSHOT_DIR"/src/*; do
      [[ -d "$d" ]] || continue
      name="$(basename "$d")"
      rel_d="src/$name"
      code="$(get_code_count_at "$SNAPSHOT_DIR" "$rel_d" --fullpath --not-match-d="$TEST_DIR_REGEX")"
      code="${code:-0}"
      BASE_MODULE_CODE_BY_NAME["$name"]="$code"
    done
  fi

  declare -A SEEN_MODULE_NAMES=()
  for name in "${!CURRENT_MODULE_CODE_BY_NAME[@]}"; do
    SEEN_MODULE_NAMES["$name"]=1
  done
  for name in "${!BASE_MODULE_CODE_BY_NAME[@]}"; do
    SEEN_MODULE_NAMES["$name"]=1
  done

  for name in "${!SEEN_MODULE_NAMES[@]}"; do
    MODULE_NAMES+=("$name")
  done
fi

MAX_NAME_LEN=9
for name in "${MODULE_NAMES[@]:-}"; do
  (( ${#name} > MAX_NAME_LEN )) && MAX_NAME_LEN=${#name}
done

for i in "${!MODULE_NAMES[@]}"; do
  module_name="${MODULE_NAMES[$i]}"
  current_code="${CURRENT_MODULE_CODE_BY_NAME[$module_name]:-0}"
  base_code="${BASE_MODULE_CODE_BY_NAME[$module_name]:-0}"
  delta_code="$(format_delta "$current_code" "$base_code")"
  printf '%s\t%s\t%s\n' "$current_code" "$module_name" "$delta_code" >>"$TMP_SORT_FILE"
done

print_sep
printf 'CLOC REPORT\n'
print_sep
print_kv "Project root:" "$PWD"
print_kv "Test dir regex:" "$TEST_DIR_REGEX"
print_kv "Git compare mode:" "$COMPARE_MODE"
print_kv "Git compare ref:" "$COMPARE_REF"
if [[ -n "$COMPARE_NOTE" ]]; then
  print_kv "Git compare note:" "$COMPARE_NOTE"
fi
print_sep

printf 'TOTALS\n'
print_sep
print_kv_delta "Production code (blank)" "$NONTEST_BLANK" "$(format_delta "$NONTEST_BLANK" "$BASE_NONTEST_BLANK")"
print_kv_delta "Production code (comment)" "$NONTEST_COMMENT" "$(format_delta "$NONTEST_COMMENT" "$BASE_NONTEST_COMMENT")"
print_kv_delta "Production code (code)" "$NONTEST_CODE" "$(format_delta "$NONTEST_CODE" "$BASE_NONTEST_CODE")"
printf '\n'
print_kv_delta "Tests (blank)" "$TEST_BLANK" "$(format_delta "$TEST_BLANK" "$BASE_TEST_BLANK")"
print_kv_delta "Tests (comment)" "$TEST_COMMENT" "$(format_delta "$TEST_COMMENT" "$BASE_TEST_COMMENT")"
print_kv_delta "Tests (code)" "$TEST_CODE" "$(format_delta "$TEST_CODE" "$BASE_TEST_CODE")"
print_sep

if [[ "$HAS_SRC" -eq 1 && ${#MODULE_NAMES[@]} -gt 0 ]]; then
  printf 'CODE PER src/* DIRECTORY (excluding tests)\n'
  print_sep
  printf "%-${MAX_NAME_LEN}s  %12s  %8s\n" "Directory" "Code lines" "Delta"
  printf "%-${MAX_NAME_LEN}s  %12s  %8s\n" "$(printf '%*s' "$MAX_NAME_LEN" '' | tr ' ' '-')" "------------" "-----"

  sort -rn "$TMP_SORT_FILE" | while IFS=$'\t' read -r code name delta; do
    printf "%-${MAX_NAME_LEN}s  %12s  %8s\n" "$name" "$code" "$delta"
  done

  print_sep
fi

printf 'DONE\n'
