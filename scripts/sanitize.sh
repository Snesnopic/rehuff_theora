#!/usr/bin/env bash
# builds the tool under every sanitizer the available compilers support and runs
# the whole corpus through each one.
#
#   scripts/sanitize.sh              every compiler found
#   scripts/sanitize.sh <c++ path>   just that one
#
# findings are counted separately for our own sources and for the vendored
# theora codec, but both have to be zero: any finding fails the run.
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"

# label:path pairs, so two clang++ in different prefixes stay distinguishable
compilers=()
if [ $# -gt 0 ]; then
  compilers+=("custom:$1")
else
  for c in "apple-clang:/usr/bin/clang++" \
           "brew-clang:/opt/homebrew/opt/llvm/bin/clang++" \
           "brew-gcc16:/opt/homebrew/bin/g++-16" \
           "brew-gcc15:/opt/homebrew/bin/g++-15" \
           "gcc:/usr/bin/g++-14"; do
    [ -x "${c#*:}" ] && compilers+=("$c")
  done
fi
[ ${#compilers[@]} -gt 0 ] || { echo "no c++ compiler found" >&2; exit 1; }

# a compiler that cannot build hello world is an environment problem, not ours.
# homebrew gcc 15 cannot parse the macos 26 sdk headers, for instance.
usable() {
  cat > "$work/probe.cpp" <<'PROBE'
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
int main(){return 0;}
PROBE
  "$1" -std=c++20 -o "$work/probe" "$work/probe.cpp" >/dev/null 2>&1
}

ours='^(src/rehuff_theora|src/verify|src/main|include/rehuff_theora|tests/api_test)'
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
status=0

for entry in "${compilers[@]}"; do
  name="${entry%%:*}"
  cxx="${entry#*:}"
  if ! usable "$cxx"; then
    printf '%-30s unusable toolchain, skipped\n' "$name"
    continue
  fi
  for san in address,undefined thread leak; do
    tag="${name}_${san//,/+}"
    dir="$work/$tag"
    if ! cmake -S . -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
         -DCMAKE_CXX_COMPILER="$cxx" \
         -DCMAKE_CXX_FLAGS="-fsanitize=$san -g -O1 -fno-omit-frame-pointer" \
         -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=$san" >/dev/null 2>&1; then
      printf '%-30s unsupported\n' "$tag"
      continue
    fi
    if ! cmake --build "$dir" >"$dir/build.log" 2>&1; then
      printf '%-30s BUILD FAILED (%s)\n' "$tag" \
       "$(grep -m1 -i 'error' "$dir/build.log" | cut -c1-60)"
      status=1
      continue
    fi
    for f in tests/data/*.ogv; do
      "$dir/bin/rehuff_theora" "$f" "$work/out.ogv" >/dev/null
    done 2>&1 | grep -E 'runtime error|ERROR: |WARNING: Thread' \
     | sed "s|$root/||" | sort -u > "$dir/findings.txt"
    "$dir/bin/rehuff_theora_api_test" tests/data "$work" >/dev/null 2>>"$dir/findings.txt"
    mine=$(grep -cE "$ours" "$dir/findings.txt")
    total=$(grep -cE 'runtime error|ERROR: |WARNING: Thread' "$dir/findings.txt")
    printf '%-30s ours %d, vendored codec %d\n' "$tag" "$mine" "$((total-mine))"
    if [ "$total" -ne 0 ]; then
      sed 's/^/    /' "$dir/findings.txt"
      status=1
    fi
  done
done
exit $status
