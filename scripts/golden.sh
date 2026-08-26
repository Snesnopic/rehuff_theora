#!/usr/bin/env bash
# golden master gate: every refactor must reproduce the reference bytes exactly.
#
#   scripts/golden.sh record            record from the windows reference exe (wine)
#   scripts/golden.sh verify <binary>   check a build against the recorded hashes
#
# the reference is reference/bin/rehuff_theora.exe run under wine, not a native
# build: the native build crashes on theora+vorbis input, so it cannot serve as
# an oracle for the whole corpus.
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
corpus="$root/tests/data"
golden="$root/tests/golden.sha256"
xfail="$root/tests/golden.xfail"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

sha() {
  if command -v sha256sum >/dev/null; then sha256sum "$1" 2>/dev/null | cut -d' ' -f1
  else shasum -a 256 "$1" 2>/dev/null | cut -d' ' -f1; fi
}

# prints the reason if the input is a known failure, non-zero exit otherwise
xfail_reason() {
  [ -f "$xfail" ] || return 1
  grep -v '^#' "$xfail" | grep -q "^$1[[:space:]]" || return 1
  grep -v '^#' "$xfail" | grep "^$1[[:space:]]" | head -1 | sed "s/^$1[[:space:]]*//"
}

run_reference() {
  WINEPREFIX="${WINEPREFIX:-$HOME/.wine-rehuff}" WINEDEBUG=-all \
    wine "$root/reference/bin/rehuff_theora.exe" "$1" "$2" >/dev/null 2>&1
}

case "${1:-}" in
record)
  command -v wine >/dev/null || { echo "wine not found" >&2; exit 1; }
  : > "$golden"
  for f in "$corpus"/*.ogv; do
    n="$(basename "$f")"
    run_reference "$f" "$work/$n"
    printf '%s  %s\n' "$(sha "$work/$n")" "$n" >> "$golden"
    echo "recorded $n"
  done
  ;;
verify)
  bin="${2:-}"
  [ -x "$bin" ] || { echo "usage: $0 verify <binary>" >&2; exit 1; }
  [ -s "$golden" ] || { echo "no golden hashes, run '$0 record' first" >&2; exit 1; }
  fail=0
  while read -r want n; do
    [ -n "$want" ] || continue
    # the big corpus files are untracked, verify whatever is present locally
    if [ ! -f "$corpus/$n" ]; then printf 'skip  %s  (not present)\n' "$n"; continue; fi
    "$bin" "$corpus/$n" "$work/$n" >/dev/null 2>&1
    got="$(sha "$work/$n")"
    if [ "$got" = "$want" ]; then
      if xfail_reason "$n" >/dev/null; then
        printf 'XPASS %s  (now passes, drop it from golden.xfail)\n' "$n"
        fail=1
      else
        printf 'ok    %s\n' "$n"
      fi
    elif reason="$(xfail_reason "$n")"; then
      printf 'xfail %s  (%s)\n' "$n" "$reason"
    else
      printf 'FAIL  %s\n        want %s\n        got  %s\n' "$n" "$want" "${got:-<no output>}"
      fail=1
    fi
  done < "$golden"
  exit $fail
  ;;
*)
  sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'
  exit 1
  ;;
esac
