#!/usr/bin/env bash
# fetches the upstream theora-exp tree this project is derived from and builds
# the two binaries used as ground truth: the original rehuff, and dump_video,
# the reference decoder that decides whether a rewrite was really lossless.
# ffmpeg is not a substitute here, see the framing defect in CLAUDE.md.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
ref="$root/reference/theora-exp-src"
[ -d "$ref" ] || git clone https://github.com/roytam1/theora-exp.git "$ref"
cflags="-I../include $(pkg-config --cflags ogg vorbis theora) -Wno-parentheses -Wno-implicit-function-declaration -O2"
libs="$(pkg-config --libs ogg vorbis vorbisenc) -lm"
make -C "$ref/unix" rehuff dump_video CFLAGS="$cflags" LIBS="$libs"
echo "built $ref/unix/rehuff and $ref/unix/dump_video"
