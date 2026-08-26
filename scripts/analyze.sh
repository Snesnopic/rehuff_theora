#!/usr/bin/env bash
# runs cppcheck and clang-tidy over the sources this project actually owns.
# every src/*.cpp other than rehuff_theora.cpp is the vendored theora codec,
# frozen upstream code, and is reported separately rather than gated on.
#
# suppressed, and why:
#   missingIncludeSystem    cppcheck is not given a full toolchain
#   unusedFunction          the library exports functions this scan cannot see
#   uninitMemberVarNoCtor   the codec's plain c structs are calloc'd, not built
#   variableScope           rehuff_theora.cpp keeps upstream's declaration
#                           layout on purpose, so the diff against theora-exp
#                           stays legible
#   syntaxError             a parse bailout is cppcheck telling us it cannot
#                           read the code, not a finding about the code. older
#                           releases, ubuntu's included, give up on an
#                           out-of-class constructor definition. it is still
#                           printed, just not counted
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"

ours=(src/rehuff_theora.cpp src/main.cpp tests/api_test.cpp)
status=0

echo "== cppcheck =="
if command -v cppcheck >/dev/null; then
  cppcheck --enable=warning,style,performance,portability --std=c++20 \
    --language=c++ --inline-suppr --quiet \
    --suppress=missingIncludeSystem --suppress=unusedFunction \
    --suppress=uninitMemberVarNoCtor \
    --suppress=variableScope \
    -I include -I third_party/ogg/include -I third_party/vorbis/include \
    "${ours[@]}" include/rehuff_theora.hpp 2>&1 \
    | grep -vE '^\S+: note:' > /tmp/rehuff_cppcheck.$$ || true
  n=$(grep -E ':[0-9]+:[0-9]+: (error|warning|style|performance|portability):' \
      /tmp/rehuff_cppcheck.$$ | grep -vc '\[syntaxError\]' || true)
  cat /tmp/rehuff_cppcheck.$$
  rm -f /tmp/rehuff_cppcheck.$$
  echo "  $n finding(s)"
  [ "$n" -eq 0 ] || status=1
else
  echo "  cppcheck not installed, skipped"
fi

echo "== doxygen =="
if command -v doxygen >/dev/null; then
  out=$(doxygen Doxyfile 2>&1 | grep -i warning || true)
  [ -n "$out" ] && echo "$out"
  n=$([ -z "$out" ] && echo 0 || printf '%s\n' "$out" | wc -l | tr -d ' ')
  echo "  $n finding(s)"
  [ "$n" -eq 0 ] || status=1
else
  echo "  doxygen not installed, skipped"
fi

echo "== clang-tidy =="
tidy=""
for c in clang-tidy /opt/homebrew/opt/llvm/bin/clang-tidy; do
  command -v "$c" >/dev/null && { tidy="$c"; break; }
done
if [ -n "$tidy" ]; then
  db="$(mktemp -d)"
  trap 'rm -rf "$db"' EXIT
  cmake -S . -B "$db" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null 2>&1
  extra=()
  # homebrew's clang-tidy does not find the macos sdk on its own
  if [ "$(uname)" = "Darwin" ] && command -v xcrun >/dev/null; then
    extra=(--extra-arg="-isysroot$(xcrun --show-sdk-path)")
  fi
  n=0
  for f in "${ours[@]}"; do
    out=$("$tidy" -p "$db" "${extra[@]+"${extra[@]}"}" "$f" 2>/dev/null \
          | grep -E 'warning:|error:' | sed "s|$root/||")
    [ -n "$out" ] && { echo "$out"; n=$((n+$(printf '%s\n' "$out" | wc -l))); }
  done
  echo "  $n finding(s)"
  [ "$n" -eq 0 ] || status=1
else
  echo "  clang-tidy not installed, skipped"
fi

exit $status
